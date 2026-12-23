#include "section_tool.hpp"

#include "ribbon_builder.hpp"
#include "value_box.hpp"
#include "spark3d/viewport/section_cut.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QComboBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QMenu>
#include <QSignalBlocker>
#include <QToolButton>

#include <algorithm>
#include <cmath>
#include <utility>

namespace spark3d::ui::desktop {

using kernel::Plane3;
using kernel::Vec3;
using viewport::SectionCut;
using viewport::SectionGrip;

namespace {

constexpr double kTurnStep = 5.0; // Degrees for a step of the mouse wheel

Vec3 MiddleOf(const document::ICommandSession& session) {
    Vec3 middle{};
    for (const auto base : {SectionCut::Base::Side, SectionCut::Base::Front, SectionCut::Base::Top}) {
        const auto cut = viewport::MiddleCut(session, base);
        const Vec3 axis = cut.Axis();
        middle = {middle.x + cut.offset * axis.x, middle.y + cut.offset * axis.y, middle.z + cut.offset * axis.z};
    }
    return middle;
}

/// The same place, with the other side cut away.
Plane3 Flipped(Plane3 plane) {
    plane.normal = {-plane.normal.x, -plane.normal.y, -plane.normal.z};
    return plane;
}

} // namespace

SectionTool::SectionTool(const document::ICommandSession& session, QWidget* host)
    : QObject(host), session_(session) {
    toolbar_ = new QFrame(host);
    toolbar_->setObjectName(QStringLiteral("sectionToolbar"));
    auto* row = new QHBoxLayout(toolbar_);
    row->setContentsMargins(4, 3, 4, 3);
    row->setSpacing(3);

    kindChoice_ = new QComboBox(toolbar_);
    kindChoice_->setObjectName(QStringLiteral("sectionKind"));
    kindChoice_->addItems({tr("Half"), tr("Quarter"), tr("Three Quarter")}); // In the order of Kind
    kindChoice_->setFocusPolicy(Qt::NoFocus);
    kindChoice_->setToolTip(tr("How much of the model is cut away"));
    connect(kindChoice_, &QComboBox::activated, this, [this](int index) { SetKind(static_cast<Kind>(index)); });
    row->addWidget(kindChoice_);

    amount_ = new ValueBox({}, toolbar_);
    amount_->setObjectName(QStringLiteral("sectionAmount"));
    amount_->setKeyboardTracking(false);
    amount_->setFocusPolicy(Qt::ClickFocus);
    amount_->setFixedWidth(84);
    connect(amount_, &ValueBox::valueChanged, this, [this](double value) {
        value_ = value;
        Show();
    });
    row->addWidget(amount_);

    const auto add = [&](const char* name, const char* icon, const QString& tip, auto run) {
        auto* button = new QToolButton(toolbar_);
        button->setObjectName(QString::fromLatin1(name));
        button->setToolTip(tip);
        button->setFocusPolicy(Qt::NoFocus);
        SetThemedIcon(button, QString::fromLatin1(icon), 20);
        connect(button, &QToolButton::clicked, this, run);
        row->addWidget(button);
        return button;
    };
    flip_ = add("sectionFlip", "flip-direction", tr("Flip Section: cut away the other side"), [this]() { Flip(); });
    turn_ = add("sectionTurn", "rotate", tr("Turn the section instead of moving it"),
                [this]() { SetTurning(turn_->isChecked()); });
    turn_->setCheckable(true);
    next_ = add("sectionContinue", "play", tr("Continue with the second plane (Enter)"), [this]() { Continue(); });
    ok_ = add("sectionOk", "ok", tr("OK (Enter)"), [this]() { Finish(); });
    add("sectionCancel", "cancel", tr("Cancel (Esc)"), [this]() { Cancel(); });
    toolbar_->hide();
}

void SectionTool::SetViewport(viewport::ViewportWidget* viewport) {
    if (viewport == viewport_) {
        return;
    }
    Finish();
    if (viewport_) {
        viewport_->disconnect(this);
    }
    viewport_ = viewport;
    if (viewport_) {
        connect(viewport_, &viewport::ViewportWidget::SectionDragged, this, &SectionTool::Drag);
        connect(viewport_, &viewport::ViewportWidget::SectionWheel, this, &SectionTool::Roll);
    }
}

void SectionTool::Start(Kind kind, const std::optional<Plane3>& chosen) {
    if (!viewport_) {
        return;
    }
    Cancel();
    before_ = viewport_->CurrentSectionView();
    kind_ = kind;
    running_ = true;
    first_.reset();
    base_.reset();
    viewport_->SetSectionView(std::nullopt); // All faces can be picked.
    viewport_->SetWindowSelect(false);
    if (chosen) {
        TakePlane(*chosen);
    } else {
        asking_ = true;
        ShowTools();
        emit PlaneWanted(tr("Click a flat face or a plane to cut the view at. Esc cancels."));
    }
}

void SectionTool::TakePlane(const Plane3& plane) {
    if (!running_ || !viewport_) {
        return;
    }
    if (std::exchange(asking_, false)) {
        emit PlaneWanted({});
    }
    base_ = viewport::CenteredAt(plane, MiddleOf(session_));
    grip_ = SectionGrip::Move;
    value_ = 0.0;
    emit Message(NeedsSecond() ? tr("Drag the section, roll the wheel or type a distance. Enter continues with the second plane.")
                               : tr("Drag the section, roll the wheel or type a distance. Enter keeps it."));
    Show();
}

bool SectionTool::NeedsSecond() const {
    return kind_ != Kind::Half && !first_;
}

Plane3 SectionTool::Current() const {
    return grip_ == SectionGrip::Move ? viewport::MovedAlong(*base_, value_) : viewport::TurnedAbout(*base_, grip_, value_);
}

void SectionTool::Show() {
    if (running_ && viewport_) {
        viewport::SectionView view;
        view.kind = kind_;
        if (first_) {
            view.first = *first_;
            if (base_) {
                view.second = Current();
            }
        } else if (base_) {
            view.first = Current();
        }
        if (base_ && grip_ == SectionGrip::Move && std::abs(value_) < 1.0e-9) {
            // Just off the face that was picked. Exactly on it, the face and the cut surface flicker.
            Plane3& moving = first_ ? *view.second : view.first;
            moving = viewport::MovedAlong(moving, 1.0e-3);
        }
        if (first_ || base_) {
            viewport_->SetSectionView(view);
        }
        viewport_->SetSectionHandle(base_ ? std::optional(Current()) : std::nullopt, grip_ != SectionGrip::Move);
    }
    ShowTools();
}

void SectionTool::ShowTools() {
    toolbar_->setVisible(running_);
    if (!running_) {
        return;
    }
    const bool turning = grip_ != SectionGrip::Move;
    const bool hasPlane = base_.has_value();
    kindChoice_->setCurrentIndex(static_cast<int>(kind_));
    {
        const QSignalBlocker quiet(amount_);
        amount_->setRange(turning ? -360.0 : -1.0e6, turning ? 360.0 : 1.0e6);
        amount_->setDecimals(2);
        if (turning) {
            amount_->ShowAsNumber(QStringLiteral("°"));
        } else {
            amount_->ShowAsLength(Unit());
        }
        amount_->setSingleStep(turning ? kTurnStep : WheelStep());
        amount_->setValue(value_);
    }
    amount_->setEnabled(hasPlane);
    flip_->setEnabled(hasPlane);
    turn_->setEnabled(hasPlane);
    turn_->setChecked(turning);
    next_->setVisible(NeedsSecond());
    next_->setEnabled(hasPlane);
    ok_->setVisible(!NeedsSecond());
    ok_->setEnabled(hasPlane);
    PlaceToolbar();
}

void SectionTool::PlaceToolbar() {
    if (!running_) {
        return;
    }
    toolbar_->adjustSize();
    // Below the line that asks for a plane
    toolbar_->move(std::max(0, (toolbar_->parentWidget()->width() - toolbar_->width()) / 2), 54);
    toolbar_->raise();
}

void SectionTool::Continue() {
    if (!running_ || !base_) {
        return;
    }
    if (!NeedsSecond()) {
        Finish();
        return;
    }
    first_ = Current();
    base_.reset();
    grip_ = SectionGrip::Move;
    value_ = 0.0;
    asking_ = true;
    Show();
    emit PlaneWanted(tr("Click the second plane or flat face. Esc cancels."));
}

void SectionTool::Finish() {
    if (!running_) {
        return;
    }
    if (!base_ || NeedsSecond()) {
        Cancel();
        return;
    }
    Stop();
    emit Message(tr("The view is cut open. End Section View shows the whole model again."));
}

void SectionTool::Cancel() {
    if (!running_) {
        return;
    }
    Stop();
    if (viewport_) {
        viewport_->SetSectionView(before_);
    }
    emit Message(tr("Ready"));
}

void SectionTool::Stop() {
    const bool wasRunning = std::exchange(running_, false);
    dragStart_.reset();
    if (viewport_) {
        if (wasRunning) {
            viewport_->SetWindowSelect(true);
        }
        viewport_->SetSectionHandle(std::nullopt);
    }
    ShowTools();
    if (std::exchange(asking_, false)) {
        emit PlaneWanted({});
    }
}

void SectionTool::EndSection() {
    if (running_) {
        Stop();
    }
    if (viewport_) {
        viewport_->SetSectionView(std::nullopt);
        emit Message(tr("The model is shown whole again."));
    }
}

void SectionTool::Flip() {
    if (!running_ || !base_) {
        return;
    }
    base_ = Flipped(*base_);
    if (grip_ != SectionGrip::TurnAlong) { // The one direction that turns over with the normal
        value_ = -value_;
    }
    Show();
}

void SectionTool::SetKind(Kind kind) {
    if (!running_ || kind == kind_) {
        return;
    }
    kind_ = kind;
    if (kind == Kind::Half && first_) {
        if (std::exchange(asking_, false)) {
            emit PlaneWanted({});
        }
        base_ = std::exchange(first_, std::nullopt);
        grip_ = SectionGrip::Move;
        value_ = 0.0;
    }
    Show();
}

void SectionTool::SetTurning(bool on) {
    if (running_ && base_ && on != (grip_ != SectionGrip::Move)) {
        Hold(on ? SectionGrip::TurnAlong : SectionGrip::Move);
        Show();
    }
}

void SectionTool::Hold(SectionGrip grip) {
    if (grip != grip_) {
        base_ = Current(); // The value counts from here on.
        grip_ = grip;
        value_ = 0.0;
    }
}

void SectionTool::Drag(SectionGrip grip, double by, bool done) {
    if (!running_ || !base_) {
        return;
    }
    if (!dragStart_) {
        Hold(grip);
        dragStart_ = value_;
    }
    // To the hundredth of a mm, the thousandth of an inch, or half a degree
    const double steps = grip != SectionGrip::Move ? 2.0 : Unit() == document::LengthUnit::Inch ? 1000.0 / 25.4 : 100.0;
    value_ = std::round((*dragStart_ + by) * steps) / steps;
    if (grip != SectionGrip::Move) {
        value_ = std::remainder(value_, 360.0);
    }
    if (done) {
        dragStart_.reset();
    }
    Show();
}

document::LengthUnit SectionTool::Unit() const {
    return document::UnitOf(session_);
}

double SectionTool::WheelStep() const {
    double size = 0.0;
    for (const auto base : {SectionCut::Base::Side, SectionCut::Base::Front, SectionCut::Base::Top}) {
        const auto [least, most] = viewport::ReachOf(session_, viewport::MiddleCut(session_, base));
        size = std::max(size, most - least);
    }
    if (!(size > 0.0)) {
        return 1.0;
    }
    const double unit = document::MillimetersIn(Unit());
    const double rough = size / 50.0 / unit;
    const double power = std::pow(10.0, std::floor(std::log10(rough)));
    const double part = rough / power;
    return std::max(0.01, unit * power * (part < 1.5 ? 1.0 : part < 3.5 ? 2.0 : part < 7.5 ? 5.0 : 10.0));
}

void SectionTool::Roll(int steps) {
    if (running_ && base_ && !dragStart_) {
        value_ += steps * (grip_ == SectionGrip::Move ? WheelStep() : kTurnStep);
        if (grip_ != SectionGrip::Move) {
            value_ = std::remainder(value_, 360.0);
        }
        Show();
    }
}

void SectionTool::ShowMenu(const QPoint& at) {
    auto* menu = new QMenu(toolbar_);
    menu->setObjectName(QStringLiteral("sectionMenu"));
    menu->setAttribute(Qt::WA_DeleteOnClose);
    const auto add = [&](const QString& text, bool enabled, auto run) {
        menu->addAction(text, this, run)->setEnabled(enabled);
    };
    const bool hasPlane = base_.has_value();
    if (NeedsSecond()) {
        add(tr("Continue"), hasPlane, [this]() { Continue(); });
    } else {
        add(tr("OK"), hasPlane, [this]() { Finish(); });
    }
    add(tr("Cancel"), true, [this]() { Cancel(); });
    menu->addSeparator();
    add(tr("Flip Section"), hasPlane, [this]() { Flip(); });
    const bool turning = grip_ != SectionGrip::Move;
    add(turning ? tr("Move Section") : tr("Turn Section"), hasPlane, [this, turning]() { SetTurning(!turning); });
    if (kind_ != Kind::Half) {
        const bool quarter = kind_ == Kind::Quarter;
        add(quarter ? tr("Three Quarter Section View") : tr("Quarter Section View"), true,
            [this, quarter]() { SetKind(quarter ? Kind::ThreeQuarter : Kind::Quarter); });
    }
    menu->popup(at);
}

} // namespace spark3d::ui::desktop
