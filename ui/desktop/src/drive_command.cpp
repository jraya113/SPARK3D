// Drive: runs a constraint or a joint through its values.
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "parameter_dialog.hpp"
#include "relation_marks.hpp"
#include "ribbon_builder.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QPushButton>
#include <QSpinBox>
#include <QTimer>
#include <QToolButton>

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>

namespace spark3d::ui::desktop {

namespace param = document::param;
using assembly::DrivenValue;

namespace {

constexpr int kFrameMs = 33;
constexpr double kReach = 1.0e5;
constexpr double kNear = 1000.0; // mm. The view shows any motion up to here

double Get(const document::FeatureNode& f, const char* name) {
    const auto it = f.parameters.find(name);
    return it == f.parameters.end() ? 0.0 : it->second;
}

double Distance(const kernel::Vec3& a, const kernel::Vec3& b) { return std::hypot(a.x - b.x, a.y - b.y, a.z - b.z); }

/// How far from its place a part is still shown moving. Further away, the view could not show it together with the rest.
double ShownReach(const document::ICommandSession& session) {
    kernel::BoundingBox all;
    bool isFirst = true;
    for (const auto& body : session.ListBodies()) {
        const auto& b = body.bounds;
        all.min = isFirst ? b.min : kernel::Vec3{std::min(all.min.x, b.min.x), std::min(all.min.y, b.min.y), std::min(all.min.z, b.min.z)};
        all.max = isFirst ? b.max : kernel::Vec3{std::max(all.max.x, b.max.x), std::max(all.max.y, b.max.y), std::max(all.max.z, b.max.z)};
        isFirst = false;
    }
    return std::max(kNear, 10.0 * Distance(all.min, all.max));
}

} // namespace

void DesktopWorkspace::ShowPlaces(const std::vector<document::ComponentPlace>& places) {
    std::vector<viewport::BodyShift> shifts;
    std::optional<double> reach;
    for (const auto& part : places) {
        if (const auto f = session_.GetFeature(part.featureId)) {
            auto place = part.place;
            if (const double moved = Distance(f->plane.origin, place.origin); moved > kNear) {
                reach = reach ? reach : ShownReach(session_);
                const double share = std::min(1.0, *reach / moved);
                const auto& from = f->plane.origin;
                place.origin = {std::lerp(from.x, place.origin.x, share), std::lerp(from.y, place.origin.y, share), std::lerp(from.z, place.origin.z, share)};
            }
            shifts.push_back({part.bodyId, document::MotionBetween(f->plane, place)});
        }
    }
    if (viewport_) {
        viewport_->SetBodyShifts(shifts);
    }
    if (shownRelations_ == Relations::None && !showsFreedom_) {
        return;
    }
    if (places.empty()) {
        ShowRelations();
    } else { // Signs and arrows stand where the parts are in the document, so they wait until the parts are back.
        relationMarks_->Show({});
        relationMarks_->ShowFreedom({});
    }
}

/// The panel that drives a constraint
class ConstraintDriving {
public:
    ConstraintDriving(DesktopWorkspace& workspace, const std::optional<document::FeatureNode>& feature,
                      const std::vector<assembly::DrivenValue>& values)
        : workspace_(workspace), feature_(feature), values_(values) {}

    void Run();

private:
    struct Row {
        ValueBox* length;
        ValueBox* angle;
    };

    void BuildPanel();
    bool IsAngle();
    double ValueOf(const Row& r);
    void Button(const char* name, const char* icon, const QString& tip, const std::function<void()>& run);
    void Stop();
    bool GoTo(double value);
    void Begin(bool fresh);
    /// Whether the value has come to `target` or gone past it, seen from the other end
    void Next();
    void BuildButtons();
    void Play(int way);
    void One(int way);

    DesktopWorkspace& workspace_;
    const std::optional<document::FeatureNode>& feature_;
    const std::vector<assembly::DrivenValue>& values_;
    ParameterDialog panel_{DesktopWorkspace::tr("Drive (%1)").arg(QString::fromStdString(feature_->name)), &workspace_};
    QComboBox* what_ = nullptr;
    Row start_;
    Row last_;
    Row now_;
    Row step_;
    QWidget* bar_ = nullptr;
    QHBoxLayout* buttons_ = nullptr;
    std::shared_ptr<document::ConstraintDrive> drive_;
    QTimer* timer_ = nullptr;
    int direction_ = 0;
    int runsLeft_ = 0;
    QCheckBox* back_ = nullptr;
    QCheckBox* contact_ = nullptr;
    QSpinBox* runs_ = nullptr;
    ValueBox* pause_ = nullptr;
};

void ConstraintDriving::Run() {
    BuildPanel();

    QObject::connect(timer_, &QTimer::timeout, &panel_, [this]() { Next(); });

    BuildButtons();

    for (auto* box : {now_.angle, now_.length}) {
        QObject::connect(box, &QDoubleSpinBox::valueChanged, &panel_, [&](double value) {
            Stop();
            GoTo(value);
        });
    }
    QObject::connect(what_, &QComboBox::currentIndexChanged, &panel_, [&]() {
        drive_.reset();
        workspace_.ShowPlaces({});
        Begin(true);
    });
    QObject::connect(contact_, &QCheckBox::toggled, &panel_, [&]() { Begin(false); });
    if (auto* again = panel_.findChild<QPushButton*>(QStringLiteral("repeatButton"))) {
        again->hide();
    }
    Begin(true);
    const bool keeps = panel_.Run();
    Stop();
    if (!keeps || !drive_ || drive_->Places().empty()) {
        workspace_.ShowPlaces({});
        return;
    }
    if (!workspace_.Report(
            workspace_.session_.KeepDriven(*drive_),
            DesktopWorkspace::tr("The parts stay where %1 has brought them.").arg(QString::fromStdString(feature_->name)))) {
        workspace_.ShowPlaces({});
    }
}

void ConstraintDriving::BuildPanel() {
    what_ = panel_.AddChoice(QStringLiteral("what"), DesktopWorkspace::tr("Moves:"), {});
    for (const auto value : values_) {
        what_->addItem(value == DrivenValue::Angle ? DesktopWorkspace::tr("The turn") : DesktopWorkspace::tr("The slide"), static_cast<int>(value));
    }
    panel_.SetShown(what_, values_.size() > 1);

    const auto row = [&](const char* name, const QString& label, double least) {
        return Row{panel_.AddLength(QString::fromLatin1(name), label, 0.0, least, kReach),
                   panel_.AddAngle(QString::fromLatin1(name) + QStringLiteral("Angle"), label, 0.0, least, kReach)};
    };
    start_ = row("start", DesktopWorkspace::tr("Start:"), -kReach);
    last_ = row("end", DesktopWorkspace::tr("End:"), -kReach);
    now_ = row("now", DesktopWorkspace::tr("Now:"), -kReach);
    step_ = row("step", DesktopWorkspace::tr("Step:"), 0.001);

    bar_ = new QWidget(&panel_);
    buttons_ = new QHBoxLayout(bar_);
    buttons_->setContentsMargins(0, 0, 0, 0);
    buttons_->setSpacing(2);

    timer_ = new QTimer(&panel_);
}

bool ConstraintDriving::IsAngle() {
    return static_cast<DrivenValue>(what_->currentData().toInt()) == DrivenValue::Angle;
}

double ConstraintDriving::ValueOf(const Row& r) {
    return (IsAngle() ? r.angle : r.length)->value();
}

void ConstraintDriving::Button(const char* name, const char* icon, const QString& tip, const std::function<void()>& run) {
    auto* made = new QToolButton(bar_);
    made->setObjectName(QString::fromLatin1(name));
    made->setToolTip(tip);
    SetThemedIcon(made, QString::fromLatin1(icon), 20);
    QObject::connect(made, &QToolButton::clicked, &panel_, run);
    buttons_->addWidget(made);
}

void ConstraintDriving::Stop() {
    timer_->stop();
    direction_ = 0;
}

bool ConstraintDriving::GoTo(double value) {
    if (!drive_) {
        return false;
    }
    const bool arrived = drive_->To(value);
    {
        auto* shown = IsAngle() ? now_.angle : now_.length;
        const QSignalBlocker quiet(shown);
        shown->setValue(drive_->Value());
    }
    workspace_.ShowPlaces(drive_->Places());
    if (const auto hit = drive_->StoppedBy()) {
        panel_.SetMessage(DesktopWorkspace::tr("%1 touches %2.").arg(workspace_.NameOfPart(hit->first), workspace_.NameOfPart(hit->second)));
    } else {
        panel_.SetMessage(arrived ? QString() : DesktopWorkspace::tr("The parts cannot go any further."));
    }
    return arrived;
}

void ConstraintDriving::Begin(bool fresh) {
    Stop();
    const auto kind = static_cast<DrivenValue>(what_->currentData().toInt());
    const double at = drive_ ? drive_->Value() : 0.0;
    const auto made = workspace_.session_.DriveConstraint(feature_->id, kind, contact_ && contact_->isChecked());
    drive_ = made ? made.value : nullptr;
    if (!drive_) {
        panel_.SetMessage(QString::fromStdString(made.error));
        return;
    }
    if (!fresh) {
        GoTo(at);
        return;
    }
    const char* limited = IsAngle() ? param::kTurnLimited : param::kSlideLimited;
    const bool hasLimits = assembly::IsJoint(static_cast<document::ConstraintKind>(static_cast<int>(Get(*feature_, param::kKind)))) &&
                           Get(*feature_, limited) != 0.0;
    const double from = hasLimits ? Get(*feature_, IsAngle() ? param::kTurnMin : param::kSlideMin) : drive_->Value();
    const double to = hasLimits ? Get(*feature_, IsAngle() ? param::kTurnMax : param::kSlideMax)
                                : drive_->Value() + (IsAngle() ? 360.0 : 10.0);
    (IsAngle() ? start_.angle : start_.length)->setValue(from);
    (IsAngle() ? last_.angle : last_.length)->setValue(to);
    (IsAngle() ? step_.angle : step_.length)->setValue(IsAngle() ? 3.0 : std::max(0.001, std::abs(to - from) / 50.0));
    for (const auto& r : {start_, last_, now_, step_}) {
        panel_.SetShown(r.angle, IsAngle());
        panel_.SetShown(r.length, !IsAngle());
    }
    GoTo(drive_->Value());
}

void ConstraintDriving::Next() {
    const double target = direction_ > 0 ? ValueOf(last_) : ValueOf(start_);
    const double way = target - drive_->Value();
    const double by = std::min(std::abs(way), ValueOf(step_));
    if (!GoTo(drive_->Value() + std::copysign(by, way))) {
        Stop();
        return;
    }
    if (std::abs(target - drive_->Value()) > 1.0e-9) {
        return;
    }
    if (back_->isChecked() && direction_ > 0) {
        direction_ = -1;
        return;
    }
    if (--runsLeft_ <= 0) {
        Stop();
    } else if (back_->isChecked()) {
        direction_ = 1;
    } else if (!GoTo(direction_ > 0 ? ValueOf(start_) : ValueOf(last_))) {
        Stop();
    }
}

void ConstraintDriving::BuildButtons() {
    panel_.AddWidget(bar_);
    pause_ = panel_.AddNumber(QStringLiteral("pause"), DesktopWorkspace::tr("Pause:"), DesktopWorkspace::tr(" s"), 0.0, 0.0, 10.0, 2);
    runs_ = panel_.AddCount(QStringLiteral("runs"), DesktopWorkspace::tr("Runs:"), 1, 1, 1000);
    back_ = panel_.AddCheck(QStringLiteral("back"), DesktopWorkspace::tr("There and back"), false);
    contact_ = panel_.AddCheck(QStringLiteral("contact"), DesktopWorkspace::tr("Stop where parts touch"), false);

    Button("driveToStart", "drive-start", DesktopWorkspace::tr("To the start"), [&]() { Stop(); GoTo(ValueOf(start_)); });
    Button("driveReverse", "drive-reverse", DesktopWorkspace::tr("Play backwards"), [&]() { Play(-1); });
    Button("driveStepBack", "drive-step-back", DesktopWorkspace::tr("One step back"), [&]() { One(-1); });
    Button("driveStop", "drive-stop", DesktopWorkspace::tr("Stop"), [this]() { Stop(); });
    Button("driveStep", "drive-step", DesktopWorkspace::tr("One step"), [&]() { One(1); });
    Button("drivePlay", "play", DesktopWorkspace::tr("Play"), [&]() { Play(1); });
    Button("driveToEnd", "drive-end", DesktopWorkspace::tr("To the end"), [&]() { Stop(); GoTo(ValueOf(last_)); });
    buttons_->addStretch();
}

void ConstraintDriving::Play(int way) {
    if (!drive_) {
        return;
    }
    const double target = way > 0 ? ValueOf(last_) : ValueOf(start_);
    if (std::abs(drive_->Value() - target) < 1.0e-9 && !GoTo(way > 0 ? ValueOf(start_) : ValueOf(last_))) {
        return;
    }
    direction_ = way;
    runsLeft_ = runs_->value();
    timer_->start(std::max(kFrameMs, static_cast<int>(pause_->value() * 1000.0)));
}

void ConstraintDriving::One(int way) {
    Stop();
    if (drive_) {
        GoTo(drive_->Value() + way * std::copysign(ValueOf(step_), ValueOf(last_) - ValueOf(start_)));
    }
}

void DesktopWorkspace::DriveConstraint(const QString& featureId) {
    const auto feature = session_.GetFeature(featureId.toStdString());
    const auto values = feature ? document::DrivenValuesOf(*feature) : std::vector<DrivenValue>{};
    if (values.empty()) {
        return;
    }
    FinishTools();
    LeaveExplodedView();
    loose_.clear();
    ShowPlaces({});
    ConstraintDriving(*this, feature, values).Run();
}

} // namespace spark3d::ui::desktop
