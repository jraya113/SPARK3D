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

    ParameterDialog panel(tr("Drive (%1)").arg(QString::fromStdString(feature->name)), this);
    auto* what = panel.AddChoice(QStringLiteral("what"), tr("Moves:"), {});
    for (const auto value : values) {
        what->addItem(value == DrivenValue::Angle ? tr("The turn") : tr("The slide"), static_cast<int>(value));
    }
    panel.SetShown(what, values.size() > 1);
    const auto isAngle = [what]() { return static_cast<DrivenValue>(what->currentData().toInt()) == DrivenValue::Angle; };

    struct Row {
        ValueBox* length;
        ValueBox* angle;
    };
    const auto row = [&](const char* name, const QString& label, double least) {
        return Row{panel.AddLength(QString::fromLatin1(name), label, 0.0, least, kReach),
                   panel.AddAngle(QString::fromLatin1(name) + QStringLiteral("Angle"), label, 0.0, least, kReach)};
    };
    const Row start = row("start", tr("Start:"), -kReach);
    const Row end = row("end", tr("End:"), -kReach);
    const Row now = row("now", tr("Now:"), -kReach);
    const Row step = row("step", tr("Step:"), 0.001);
    const auto valueOf = [&](const Row& r) { return (isAngle() ? r.angle : r.length)->value(); };

    auto* bar = new QWidget(&panel);
    auto* buttons = new QHBoxLayout(bar);
    buttons->setContentsMargins(0, 0, 0, 0);
    buttons->setSpacing(2);
    const auto button = [&](const char* name, const char* icon, const QString& tip, const std::function<void()>& run) {
        auto* made = new QToolButton(bar);
        made->setObjectName(QString::fromLatin1(name));
        made->setToolTip(tip);
        SetThemedIcon(made, QString::fromLatin1(icon), 20);
        connect(made, &QToolButton::clicked, &panel, run);
        buttons->addWidget(made);
    };

    std::shared_ptr<document::ConstraintDrive> drive;
    auto* timer = new QTimer(&panel);
    int direction = 0;
    int runsLeft = 0;
    QCheckBox* back = nullptr;
    QCheckBox* contact = nullptr;
    QSpinBox* runs = nullptr;

    const auto stop = [&]() {
        timer->stop();
        direction = 0;
    };
    const auto goTo = [&](double value) {
        if (!drive) {
            return false;
        }
        const bool arrived = drive->To(value);
        {
            auto* shown = isAngle() ? now.angle : now.length;
            const QSignalBlocker quiet(shown);
            shown->setValue(drive->Value());
        }
        ShowPlaces(drive->Places());
        if (const auto hit = drive->StoppedBy()) {
            panel.SetMessage(tr("%1 touches %2.").arg(NameOfPart(hit->first), NameOfPart(hit->second)));
        } else {
            panel.SetMessage(arrived ? QString() : tr("The parts cannot go any further."));
        }
        return arrived;
    };
    const auto begin = [&](bool fresh) {
        stop();
        const auto kind = static_cast<DrivenValue>(what->currentData().toInt());
        const double at = drive ? drive->Value() : 0.0;
        const auto made = session_.DriveConstraint(feature->id, kind, contact && contact->isChecked());
        drive = made ? made.value : nullptr;
        if (!drive) {
            panel.SetMessage(QString::fromStdString(made.error));
            return;
        }
        if (!fresh) {
            goTo(at);
            return;
        }
        const char* limited = isAngle() ? param::kTurnLimited : param::kSlideLimited;
        const bool hasLimits = assembly::IsJoint(static_cast<document::ConstraintKind>(static_cast<int>(Get(*feature, param::kKind)))) &&
                               Get(*feature, limited) != 0.0;
        const double from = hasLimits ? Get(*feature, isAngle() ? param::kTurnMin : param::kSlideMin) : drive->Value();
        const double to = hasLimits ? Get(*feature, isAngle() ? param::kTurnMax : param::kSlideMax)
                                    : drive->Value() + (isAngle() ? 360.0 : 10.0);
        (isAngle() ? start.angle : start.length)->setValue(from);
        (isAngle() ? end.angle : end.length)->setValue(to);
        (isAngle() ? step.angle : step.length)->setValue(isAngle() ? 3.0 : std::max(0.001, std::abs(to - from) / 50.0));
        for (const auto& r : {start, end, now, step}) {
            panel.SetShown(r.angle, isAngle());
            panel.SetShown(r.length, !isAngle());
        }
        goTo(drive->Value());
    };
    // Whether the value has come to `target` or gone past it, seen from the other end
    const auto next = [&]() {
        const double target = direction > 0 ? valueOf(end) : valueOf(start);
        const double way = target - drive->Value();
        const double by = std::min(std::abs(way), valueOf(step));
        if (!goTo(drive->Value() + std::copysign(by, way))) {
            stop();
            return;
        }
        if (std::abs(target - drive->Value()) > 1.0e-9) {
            return;
        }
        if (back->isChecked() && direction > 0) {
            direction = -1;
            return;
        }
        if (--runsLeft <= 0) {
            stop();
        } else if (back->isChecked()) {
            direction = 1;
        } else if (!goTo(direction > 0 ? valueOf(start) : valueOf(end))) {
            stop();
        }
    };
    connect(timer, &QTimer::timeout, &panel, next);

    panel.AddWidget(bar);
    auto* pause = panel.AddNumber(QStringLiteral("pause"), tr("Pause:"), tr(" s"), 0.0, 0.0, 10.0, 2);
    runs = panel.AddCount(QStringLiteral("runs"), tr("Runs:"), 1, 1, 1000);
    back = panel.AddCheck(QStringLiteral("back"), tr("There and back"), false);
    contact = panel.AddCheck(QStringLiteral("contact"), tr("Stop where parts touch"), false);

    const auto play = [&](int way) {
        if (!drive) {
            return;
        }
        const double target = way > 0 ? valueOf(end) : valueOf(start);
        if (std::abs(drive->Value() - target) < 1.0e-9 && !goTo(way > 0 ? valueOf(start) : valueOf(end))) {
            return;
        }
        direction = way;
        runsLeft = runs->value();
        timer->start(std::max(kFrameMs, static_cast<int>(pause->value() * 1000.0)));
    };
    const auto one = [&](int way) {
        stop();
        if (drive) {
            goTo(drive->Value() + way * std::copysign(valueOf(step), valueOf(end) - valueOf(start)));
        }
    };
    button("driveToStart", "drive-start", tr("To the start"), [&]() { stop(); goTo(valueOf(start)); });
    button("driveReverse", "drive-reverse", tr("Play backwards"), [&]() { play(-1); });
    button("driveStepBack", "drive-step-back", tr("One step back"), [&]() { one(-1); });
    button("driveStop", "drive-stop", tr("Stop"), stop);
    button("driveStep", "drive-step", tr("One step"), [&]() { one(1); });
    button("drivePlay", "play", tr("Play"), [&]() { play(1); });
    button("driveToEnd", "drive-end", tr("To the end"), [&]() { stop(); goTo(valueOf(end)); });
    buttons->addStretch();

    for (auto* box : {now.angle, now.length}) {
        connect(box, &QDoubleSpinBox::valueChanged, &panel, [&](double value) {
            stop();
            goTo(value);
        });
    }
    connect(what, &QComboBox::currentIndexChanged, &panel, [&]() {
        drive.reset();
        ShowPlaces({});
        begin(true);
    });
    connect(contact, &QCheckBox::toggled, &panel, [&]() { begin(false); });
    if (auto* again = panel.findChild<QPushButton*>(QStringLiteral("repeatButton"))) {
        again->hide();
    }
    begin(true);
    const bool keeps = panel.Run();
    stop();
    if (!keeps || !drive || drive->Places().empty()) {
        ShowPlaces({});
        return;
    }
    if (!Report(session_.KeepDriven(*drive), tr("The parts stay where %1 has brought them.").arg(QString::fromStdString(feature->name)))) {
        ShowPlaces({});
    }
}

} // namespace spark3d::ui::desktop
