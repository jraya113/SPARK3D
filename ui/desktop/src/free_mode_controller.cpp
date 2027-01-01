#include "free_mode_controller.hpp"

#include "motion_forms.hpp"
#include "parameter_dialog.hpp"
#include "ribbon_builder.hpp"
#include "spark3d/constants/physical_constants.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QApplication>
#include <QComboBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QShortcut>
#include <QToolButton>

#include <algorithm>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

constexpr double kGravity = 1000.0 * constants::kStandardGravity; // mm/s²
constexpr int kFrameMs = 16;

} // namespace

FreeModeController::FreeModeController(DesktopWorkspace& workspace) : QObject(&workspace), workspace_(workspace) {
    setObjectName(QStringLiteral("freeModeController"));
    timer_.setInterval(kFrameMs);
    connect(&timer_, &QTimer::timeout, this, &FreeModeController::Tick);
    // Whatever changes the document, its parts are where they belong again.
    connect(&workspace_, &DesktopWorkspace::DocumentMutated, this, &FreeModeController::PutBack);
}

FreeModeController::~FreeModeController() = default;

FreeModeController* FreeModeController::Of(const DesktopWorkspace& workspace) {
    return workspace.findChild<FreeModeController*>(QStringLiteral("freeModeController"), Qt::FindDirectChildrenOnly);
}

void FreeModeController::BuildBar() {
    bar_ = new QFrame(workspace_.viewport_);
    bar_->setObjectName(QStringLiteral("freeModeBar"));
    bar_->setFrameShape(QFrame::StyledPanel);
    bar_->setAutoFillBackground(true);
    auto* row = new QHBoxLayout(bar_);
    row->setContentsMargins(8, 4, 8, 4);
    row->addWidget(new QLabel(tr("Free Mode"), bar_));
    gravity_ = new QComboBox(bar_);
    gravity_->setObjectName(QStringLiteral("freeModeGravity"));
    gravity_->setToolTip(tr("Which way the parts fall"));
    gravity_->addItems(MotionForms::Directions());
    gravity_->addItem(tr("No gravity"));
    gravity_->setFocusPolicy(Qt::NoFocus);
    connect(gravity_, &QComboBox::activated, this, &FreeModeController::TurnGravity);
    row->addWidget(gravity_);
    const auto button = [&](const char* name, const char* icon, const QString& text, const QString& tip) {
        auto* made = new QToolButton(bar_);
        made->setObjectName(QString::fromLatin1(name));
        made->setText(text);
        made->setToolTip(tip);
        made->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        made->setAutoRaise(true);
        made->setFocusPolicy(Qt::NoFocus);
        SetThemedIcon(made, QString::fromLatin1(icon), 20);
        row->addWidget(made);
        return made;
    };
    collides_ = button("freeModeCollides", "contact-set", tr("Collisions"), tr("Parts stop each other. Parts that a joint connects still pass through each other"));
    collides_->setCheckable(true);
    connect(collides_, &QToolButton::toggled, this, [this](bool on) {
        if (live_) {
            live_->SetCollides(on);
        }
    });
    connect(button("freeModeKeep", "ok", tr("Keep Position"), tr("Leaves the parts where they are now")), &QToolButton::clicked, this, &FreeModeController::KeepPosition);
    connect(button("freeModePutBack", "cancel", tr("Put Everything Back"), tr("Puts every part back where it was (Esc)")), &QToolButton::clicked, this,
            [this]() {
                PutBack();
                emit workspace_.StatusMessage(tr("Every part is back in its place."));
            });
    auto* escape = new QShortcut(QKeySequence(Qt::Key_Escape), bar_, nullptr, nullptr, Qt::WindowShortcut);
    connect(escape, &QShortcut::activated, this, &FreeModeController::PutBack);
}

void FreeModeController::PlaceBar() {
    bar_->adjustSize();
    bar_->move(std::max(0, (workspace_.viewport_->width() - bar_->width()) / 2), 12);
    bar_->show();
    bar_->raise();
}

void FreeModeController::Start() {
    if (live_) {
        PutBack();
        return;
    }
    if (!workspace_.viewport_) {
        return;
    }
    if (!workspace_.HasComponents()) {
        workspace_.Refuse(tr("Free Mode lets the parts of an assembly go. Place parts and connect them with joints first."));
        return;
    }
    if (!bar_) {
        BuildBar();
    }
    workspace_.LeaveExplodedView();
    workspace_.loose_.clear();
    motion::MotionBook none;
    auto study = motion::NewStudy(none, workspace_.session_);
    study.collides = collides_->isChecked();
    QApplication::setOverrideCursor(Qt::WaitCursor); // Dividing the parts into convex pieces can take a moment.
    auto scene = motion::SceneOf(workspace_.session_, study, [this](const std::string& body) { return workspace_.MaterialOfBody(body).density; }, true);
    if (scene) {
        scene.value.scene.gravity = Gravity(); // From the first moment, or the parts would go on drifting without it.
    }
    auto live = scene ? motion::LiveMotion::Start(std::move(scene.value)) : kernel::Result<std::unique_ptr<motion::LiveMotion>>::Failure(scene.error);
    QApplication::restoreOverrideCursor();
    if (!live) {
        workspace_.Refuse(QString::fromStdString(live.error));
        return;
    }
    live_ = std::move(live.value);
    workspace_.formDrag_ = [this](const std::string& body, const kernel::Vec3& point, bool begins) {
        if (!live_) {
            return;
        }
        if (!begins) {
            live_->PullTo(point);
        } else if (!live_->Grab(body, point)) {
            emit workspace_.StatusMessage(tr("%1 holds still.").arg(workspace_.NameOfPart(body)));
        }
    };
    connect(workspace_.viewport_, &viewport::ViewportWidget::BodyDragFinished, this, [this]() {
        if (live_) {
            live_->Release();
        }
    });
    workspace_.UpdateBodyDrags();
    PlaceBar();
    timer_.start();
    emit workspace_.StatusMessage(tr("The parts are free. Drag one to pull it, or choose which way they fall."));
}

void FreeModeController::Tick() {
    if (const auto error = live_->Error(); !error.empty()) {
        PutBack();
        workspace_.Refuse(QString::fromStdString(error));
        return;
    }
    places_ = live_->Places();
    workspace_.ShowPlaces(places_);
}

void FreeModeController::TurnGravity() {
    if (live_) {
        live_->SetGravity(Gravity());
    }
}

kernel::Vec3 FreeModeController::Gravity() const {
    const int index = gravity_->currentIndex();
    const auto way = index < gravity_->count() - 1 ? MotionForms::DirectionAt(index) : kernel::Vec3{};
    return {way.x * kGravity, way.y * kGravity, way.z * kGravity};
}

void FreeModeController::End() {
    timer_.stop();
    live_.reset();
    disconnect(workspace_.viewport_, &viewport::ViewportWidget::BodyDragFinished, this, nullptr);
    workspace_.formDrag_ = nullptr;
    workspace_.formDragBody_.clear();
    workspace_.UpdateBodyDrags();
    bar_->hide();
}

void FreeModeController::PutBack() {
    if (!live_) {
        return;
    }
    End();
    places_.clear();
    workspace_.ShowPlaces({});
}

void FreeModeController::KeepPosition() {
    if (!live_) {
        return;
    }
    End();
    const auto places = std::exchange(places_, {});
    if (places.empty() || !workspace_.Report(workspace_.session_.SetComponentPlaces(places), tr("The parts stay where they are now."))) {
        workspace_.ShowPlaces({});
    }
}

} // namespace spark3d::ui::desktop
