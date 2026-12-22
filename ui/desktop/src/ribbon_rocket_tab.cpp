#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "ribbon_builder.hpp"
#include "rocket_panel.hpp"
#if defined(SPARK3D_HAS_ROCKET_FLIGHT) && defined(SPARK3D_HAS_AIRCRAFT)
#define SPARK3D_CAN_PLAY_ROCKETS
#include "aircraft.hpp"
#include "flight_player.hpp"
#endif

#include <QDockWidget>
#include <QTabWidget>
#include <QToolButton>

#include <algorithm>
#include <cmath>

namespace spark3d::ui::desktop {

void DesktopWorkspace::BuildRocketTab() {
    const auto large = [this](const RibbonItem& item) -> QWidget* { return MakeLargeButton(this, item); };
    rocketTabIndex_ = ribbon_->addTab(
        MakeRibbonTab(
            ribbon_,
            {{tr("Body"),
              {large(CommandItem("noseConeButton", tr("Nose\nCone"), "rocket.nose", tr("Starts a rocket with its nose cone"))),
               large(CommandItem("bodyTubeButton", tr("Body\nTube"), "rocket.tube", tr("Adds a tube behind the last part"))),
               large(CommandItem("rocketTransitionButton", tr("Transition"), "rocket.transition",
                                 tr("Changes the diameter between two tubes, or narrows the tail"))),
               large(CommandItem("sideBoostersButton", tr("Side\nBoosters"), "rocket.sides",
                                 tr("Starts small rockets around a tube, which can drop off in flight")))}},
             {tr("Attach"),
              {large(CommandItem("rocketFinsButton", tr("Fins"), "rocket.fins", tr("Adds equal fins around a tube"))),
               large(CommandItem("launchLugButton", tr("Launch\nLug"), "rocket.lug",
                                 tr("Adds the small tube that slides along the launch rod")))}},
             {tr("Inside"),
              {large(CommandItem("motorMountButton", tr("Motor\nMount"), "rocket.mount",
                                 tr("Adds the tube that holds the motor, with its centering rings"))),
               large(CommandItem("rocketLoadButton", tr("Parachute\nor Load"), "rocket.load",
                                 tr("Adds the weight of a parachute, electronics or ballast")))}},
             {tr("Flight"),
              {large(CommandItem("rocketFlightButton", tr("Rocket\nFlight"), "rocket.flight",
                                 tr("Shows the stability and the expected height, and takes a motor")))}}}),
        tr("Rocket"));
}

void DesktopWorkspace::BuildRocketPanel() {
    rocketDock_ = new QDockWidget(tr("Rocket Flight"), this);
    rocketDock_->setObjectName(QStringLiteral("rocketDock"));
    rocketDock_->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
    rocketPanel_ = new RocketPanel(session_, rocketDock_);
    rocketDock_->setWidget(rocketPanel_);
    addDockWidget(Qt::RightDockWidgetArea, rocketDock_);
    rocketDock_->hide();
    connect(rocketPanel_, &RocketPanel::SetupChanged, this, &DesktopWorkspace::UpdateDocumentTitle);
    connect(rocketPanel_, &RocketPanel::PlayRequested, this, &DesktopWorkspace::PlayRocketFlight);
    connect(rocketPanel_, &RocketPanel::FlightOutdated, this, &DesktopWorkspace::StopRocketFlight);
}

#ifdef SPARK3D_CAN_PLAY_ROCKETS

void DesktopWorkspace::PlayRocketFlight() {
    if (!viewport_ || !rocketPanel_->Flight()) {
        return;
    }
    ribbon_->setCurrentIndex(rocketTabIndex_); // This also ends the flight of an aircraft.
    if (!rocketFlightDock_) {
        rocketFlightDock_ = new QDockWidget(tr("Flight"), this);
        rocketFlightDock_->setObjectName(QStringLiteral("rocketFlightDock"));
        rocketFlightDock_->setFeatures(QDockWidget::NoDockWidgetFeatures);
        rocketPlayer_ = new FlightPlayer(rocketFlightDock_);
        rocketFlightDock_->setWidget(rocketPlayer_);
        addDockWidget(Qt::BottomDockWidgetArea, rocketFlightDock_);
        connect(rocketPlayer_, &FlightPlayer::CloseRequested, this, &DesktopWorkspace::StopRocketFlight);
    }
    // The rocket stands on Z in the model, and flies along X.
    const double half = std::sqrt(0.5);
    std::vector<FlightPlayer::Drop> drops;
    const auto& dropped = rocketPanel_->Flight()->drops;
    for (std::size_t i = 1; i < dropped.size(); ++i) {
        if (dropped[i]) {
            drops.push_back({dropped[i]->first, rocketPanel_->Bodies(static_cast<int>(i))});
        }
    }
    const auto& sides = rocketPanel_->Flight()->sideDrops;
    for (std::size_t i = 0; i < sides.size(); ++i) {
        if (sides[i]) {
            drops.push_back({sides[i]->first, rocketPanel_->SideBodies(static_cast<int>(i))});
        }
    }
    std::ranges::sort(drops, {}, &FlightPlayer::Drop::time);
    rocketFlightDock_->show();
    rocketPlayer_->Play(viewport_, rocketPanel_->Bodies(), rocketPanel_->Center(),
                        {rocketPanel_->Flight()->record, {}, {}}, {half, 0.0, half, 0.0}, std::move(drops));
}

void DesktopWorkspace::StopRocketFlight() {
    if (rocketPlayer_ && rocketPlayer_->IsShown()) {
        rocketPlayer_->Stop();
        rocketFlightDock_->hide();
    }
}

#else

void DesktopWorkspace::PlayRocketFlight() {}

void DesktopWorkspace::StopRocketFlight() {}

#endif

void DesktopWorkspace::OnRocketFlight() {
    rocketPanel_->Refresh();
    rocketDock_->show();
    rocketDock_->raise();
}

} // namespace spark3d::ui::desktop
