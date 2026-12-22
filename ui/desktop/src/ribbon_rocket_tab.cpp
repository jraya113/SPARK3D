#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "ribbon_builder.hpp"
#include "rocket_panel.hpp"

#include <QDockWidget>
#include <QTabWidget>
#include <QToolButton>

namespace spark3d::ui::desktop {

void DesktopWorkspace::BuildRocketTab() {
    const auto large = [this](const RibbonItem& item) -> QWidget* { return MakeLargeButton(this, item); };
    ribbon_->addTab(
        MakeRibbonTab(
            ribbon_,
            {{tr("Body"),
              {large(CommandItem("noseConeButton", tr("Nose\nCone"), "rocket.nose", tr("Starts a rocket with its nose cone"))),
               large(CommandItem("bodyTubeButton", tr("Body\nTube"), "rocket.tube", tr("Adds a tube behind the last part"))),
               large(CommandItem("rocketTransitionButton", tr("Transition"), "rocket.transition",
                                 tr("Changes the diameter between two tubes, or narrows the tail")))}},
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
}

void DesktopWorkspace::OnRocketFlight() {
    rocketPanel_->Refresh();
    rocketDock_->show();
    rocketDock_->raise();
}

} // namespace spark3d::ui::desktop
