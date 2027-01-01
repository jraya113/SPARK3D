#include "rocket_tab.hpp"

#include "ribbon_builder.hpp"
#include "rocket_panel.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"
#if defined(SPARK3D_HAS_ROCKET_FLIGHT) && defined(SPARK3D_HAS_AIRCRAFT)
#define SPARK3D_CAN_PLAY_ROCKETS
#include "aircraft.hpp"
#include "flight_player.hpp"
#endif
#ifdef SPARK3D_HAS_SIMULATION
#include "simulation.hpp"
#endif

#include <QDockWidget>
#include <QTabWidget>
#include <QToolButton>

#include <algorithm>
#include <cmath>

namespace spark3d::ui::desktop {

RocketTab::RocketTab(DesktopWorkspace& workspace)
    : QObject(&workspace),
      workspace_(workspace) {
    const auto large = [this](const RibbonItem& item) -> QWidget* { return MakeLargeButton(&workspace_, item); };
    rocketTabIndex_ = workspace_.ribbon_->addTab(
        MakeRibbonTab(
            workspace_.ribbon_,
            {{tr("Body"),
              {large(workspace_.CommandItem("noseConeButton", tr("Nose\nCone"), "rocket.nose", tr("Starts a rocket with its nose cone"))),
               large(workspace_.CommandItem("bodyTubeButton", tr("Body\nTube"), "rocket.tube", tr("Adds a tube behind the last part"))),
               large(workspace_.CommandItem("rocketTransitionButton", tr("Transition"), "rocket.transition",
                                 tr("Changes the diameter between two tubes, or narrows the tail"))),
               large(workspace_.CommandItem("sideBoostersButton", tr("Side\nBoosters"), "rocket.sides",
                                 tr("Starts small rockets around a tube, which can drop off in flight")))}},
             {tr("Attach"),
              {large(workspace_.CommandItem("rocketFinsButton", tr("Fins"), "rocket.fins", tr("Adds equal fins around a tube"))),
               large(workspace_.CommandItem("launchLugButton", tr("Launch\nLug"), "rocket.lug",
                                 tr("Adds the small tube that slides along the launch rod"))),
               large(workspace_.CommandItem("railButtonsButton", tr("Rail\nButtons"), "rocket.buttons",
                                 tr("Adds the round buttons that slide in the slot of a launch rail")))}},
             {tr("Inside"),
              {large(workspace_.CommandItem("motorMountButton", tr("Motor\nMount"), "rocket.mount",
                                 tr("Adds the tube that holds the motor, with its centering rings"))),
               large(workspace_.CommandItem("rocketLoadButton", tr("Parachute\nor Load"), "rocket.load",
                                 tr("Adds the weight of a parachute, electronics or ballast")))}},
             {tr("Flight"),
              {large(workspace_.CommandItem("rocketFlightButton", tr("Rocket\nFlight"), "rocket.flight",
                                 tr("Shows the stability and the expected height, and takes a motor")))}}}),
        tr("Rocket"));
}

void RocketTab::BuildRocketPanel() {
    rocketDock_ = new QDockWidget(tr("Rocket Flight"), &workspace_);
    rocketDock_->setObjectName(QStringLiteral("rocketDock"));
    rocketDock_->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
    rocketPanel_ = new RocketPanel(workspace_.session_, rocketDock_);
    rocketDock_->setWidget(rocketPanel_);
    workspace_.addDockWidget(Qt::RightDockWidgetArea, rocketDock_);
    rocketDock_->hide();
    connect(rocketPanel_, &RocketPanel::SetupChanged, &workspace_, &DesktopWorkspace::UpdateDocumentTitle);
    connect(rocketPanel_, &RocketPanel::PlayRequested, this, &RocketTab::PlayRocketFlight);
    connect(rocketPanel_, &RocketPanel::StrengthRequested, this, &RocketTab::OnFinStrength);
    connect(rocketPanel_, &RocketPanel::AirflowRequested, this, &RocketTab::OnRocketAirflow);
    connect(rocketPanel_, &RocketPanel::FlightOutdated, this, &RocketTab::StopRocketFlight);
}

#ifdef SPARK3D_CAN_PLAY_ROCKETS

void RocketTab::PlayRocketFlight() {
    if (!workspace_.viewport_ || !rocketPanel_->Flight()) {
        return;
    }
    workspace_.ribbon_->setCurrentIndex(rocketTabIndex_); // This also ends the flight of an aircraft.
    if (!rocketFlightDock_) {
        rocketFlightDock_ = new QDockWidget(tr("Flight"), &workspace_);
        rocketFlightDock_->setObjectName(QStringLiteral("rocketFlightDock"));
        rocketFlightDock_->setFeatures(QDockWidget::NoDockWidgetFeatures);
        rocketPlayer_ = new FlightPlayer(rocketFlightDock_);
        rocketFlightDock_->setWidget(rocketPlayer_);
        workspace_.addDockWidget(Qt::BottomDockWidgetArea, rocketFlightDock_);
        connect(rocketPlayer_, &FlightPlayer::CloseRequested, this, &RocketTab::StopRocketFlight);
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
    rocketPlayer_->SetUnits(FlightUnits(document::UnitOf(workspace_.session_)));
    rocketPlayer_->Play(workspace_.viewport_, rocketPanel_->Bodies(), rocketPanel_->Center(),
                        {rocketPanel_->Flight()->record, {}, {}}, {half, 0.0, half, 0.0}, std::move(drops));
}

void RocketTab::StopRocketFlight() {
    if (rocketPlayer_ && rocketPlayer_->IsShown()) {
        rocketPlayer_->Stop();
        rocketFlightDock_->hide();
    }
}

#else

void RocketTab::PlayRocketFlight() {}

void RocketTab::StopRocketFlight() {}

#endif

#ifdef SPARK3D_HAS_SIMULATION

void RocketTab::OnFinStrength() {
    const auto fin = rocketPanel_->ChooseFin();
    if (!fin) {
        return;
    }
    // The flat sides are the largest faces. The root lies nearest to the axis of the body, and both
    // the root and the edge outside look along the fin.
    const auto faces = workspace_.session_.ListFaces(fin->bodyId);
    const auto side = std::ranges::max_element(faces, {}, [](const auto& f) { return f.info.area; });
    const document::FaceRef* root = nullptr;
    double nearest = 0.0;
    for (const auto& face : faces) {
        const auto& normal = face.info.normal;
        const double across = side->info.normal.x * normal.x + side->info.normal.y * normal.y;
        if (std::abs(normal.z) > 1.0e-3 || std::abs(across) > 1.0e-3) {
            continue;
        }
        const double away = std::hypot(face.info.centroid.x - fin->axis.x, face.info.centroid.y - fin->axis.y);
        if (!root || away < nearest) {
            root = &face;
            nearest = away;
        }
    }
    if (!root) {
        emit workspace_.StatusMessage(tr("The root of the fin was not found. Start a study in the Simulate tab instead."));
        return;
    }
    simulation::Study study;
    study.name = tr("Strength of %1").arg(QString::fromStdString(fin->name)).toStdString();
    study.bodyId = fin->bodyId;
    const auto* material = materials::Find(fin->material);
    if (material) {
        study.material = simulation::FromLibrary(*material);
        if (study.material.yieldMPa <= 0.0) { // The strength of wood is known in bending, which is what the fin does.
            study.material.yieldMPa = material->bendingStrength.value_or(0.0);
        }
    }
    simulation::Support glue;
    glue.name = tr("Glued root").toStdString();
    glue.faceIds = {root->id};
    study.supports.push_back(glue);
    simulation::Load air;
    air.name = tr("Air at %1, %2° from the side").arg(FlightUnits(document::UnitOf(workspace_.session_)).Speed(fin->speed)).arg(kFinLoadAngle).toStdString();
    air.faceIds = {side->id};
    air.magnitude = fin->force;
    study.loads.push_back(air);
    workspace_.ribbon_->setCurrentIndex(workspace_.simulateTabIndex_);
    workspace_.simulation_->Add(std::move(study), material ? tr("The study of one fin is ready. Press Simulate.")
                                                : tr("The study of one fin is ready, but the stiffness of its material is not known. "
                                                     "Choose a material, then press Simulate."));
}

void RocketTab::OnRocketAirflow() {
    const auto wind = rocketPanel_->StudyWind();
    if (!wind) {
        return;
    }
    const auto drag = QString::fromStdString(simulation::NumberText(wind->drag));
    simulation::Study study;
    study.name = tr("Air around %1").arg(QString::fromStdString(wind->name)).toStdString();
    study.kind = simulation::StudyKind::Flow;
    study.bodyId = wind->noseBodyId;
    study.rocketId = wind->rocketId;
    study.fluid = {tr("Air at the launch site").toStdString(), wind->density, 1000.0 * wind->viscosity};
    simulation::Load air;
    air.name = tr("Air at %1 (quick estimate: %2 N of drag)").arg(FlightUnits(document::UnitOf(workspace_.session_)).Speed(wind->speed)).arg(drag).toStdString();
    air.kind = simulation::LoadKind::Wind;
    air.magnitude = wind->speed;
    air.along = simulation::LoadDirection::Vector;
    air.direction = {0.0, 0.0, -1.0};
    study.loads.push_back(air);
    workspace_.ribbon_->setCurrentIndex(workspace_.simulateTabIndex_);
    workspace_.simulation_->Add(std::move(study), tr("The study of the air is ready. Press Simulate, which takes some minutes. "
                                          "The quick estimate is %1 N of drag.").arg(drag));
}

#else

void RocketTab::OnFinStrength() {}

void RocketTab::OnRocketAirflow() {}

#endif

void RocketTab::OnRocketFlight() {
    rocketPanel_->Refresh();
    if (workspace_.byTouch_) {
        rocketPanel_->RunInCommandPanel();
        return;
    }
    rocketDock_->show();
    rocketDock_->raise();
}

std::string RocketTab::SetupText() const {
    return rocketPanel_->SetupText();
}

void RocketTab::SetSetupText(const std::string& text) {
    rocketPanel_->SetSetupText(text);
}

void RocketTab::Refresh() {
    rocketPanel_->Refresh();
}

void RocketTab::HidePanel() {
    rocketDock_->hide();
}

} // namespace spark3d::ui::desktop
