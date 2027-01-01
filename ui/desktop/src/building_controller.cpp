// The Building tab: what the document keeps, and its picture. Its checks and lists are in building_results.cpp.
#include "building_controller.hpp"

#include "background_work.hpp"
#include "building_panel.hpp"
#include "file_dialogs.hpp"
#include "formula_reader.hpp"
#include "parameter_dialog.hpp"
#include "picked_file.hpp"
#include "render_building.hpp"
#include "ribbon_builder.hpp"
#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/part_details.hpp"
#include "spark3d/bim/part_form.hpp"
#include "spark3d/bim/shared_building.hpp"
#include "spark3d/bim_engines/building_files.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"
#include "spark3d/viewport/model_scene.hpp"
#include "spark3d/viewport/viewport_widget.hpp"
#ifdef SPARK3D_HAS_PDM
#include "building_team.hpp"
#include "pdm_page.hpp"
#endif

#include <QCheckBox>
#include <QDockWidget>
#include <QListWidget>
#include <QComboBox>
#include <QMessageBox>
#include <QTabWidget>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <map>
#include <utility>

namespace spark3d::ui::desktop {

using bim::IfcDocument;
using bim::IfcDiscipline;

namespace {

constexpr IfcDiscipline kTrades[] = {IfcDiscipline::Architecture, IfcDiscipline::Structure, IfcDiscipline::MEP, IfcDiscipline::Site};

/// Looks at the origin from the same side, from so far away that a house fits into the view
viewport::CameraState ForFirstWalls(viewport::CameraState camera) {
    constexpr double kAway = 40000.0; // Millimeters
    const auto [x, y, z] = camera.position;
    const auto [fx, fy, fz] = camera.focalPoint;
    const double away = std::hypot(x - fx, y - fy, z - fz);
    if (away > 0.0) {
        const double scale = kAway / away;
        camera.position = {(x - fx) * scale, (y - fy) * scale, (z - fz) * scale};
        camera.focalPoint = {0.0, 0.0, 0.0};
        camera.parallelScale = kAway / 4.0;
    }
    return camera;
}

} // namespace

BuildingController::BuildingController(DesktopWorkspace& workspace) : QObject(&workspace), workspace_(workspace) {
    setObjectName(QStringLiteral("buildingController"));
    BuildTab();
    BuildPanel();
    drag_ = new BuildingDrag({[this]() { return IsTabOpen() ? Building() : nullptr; }, [this]() { return ShownSelection(); },
                              [this]() { return workspace_.Unit(); }, [this](IfcDocument building, const QString& message) { Store(std::move(building), message); },
                              [this](const QString& text) { emit workspace_.StatusMessage(text); }},
                             this);
    coordination_ = new BuildingCoordination(CoordinationHost(), this);
#ifdef SPARK3D_HAS_PDM
    BuildingTeam::Host team;
    const auto shared = CoordinationHost();
    team.window = shared.window;
    team.building = shared.building;
    team.store = shared.store;
    team.storeFromVault = [this](IfcDocument building, const QString& message) {
        const bool isStored = StoreFreely(std::move(building), message);
        Refresh();
        return isStored;
    };
    team.selected = shared.selected;
    team.refuse = shared.refuse;
    team.vault = [this]() -> PdmPage& {
        if (!workspace_.pdmPage_) {
            workspace_.MakePdmPage(); // The Spark Vault tab was not opened yet.
            workspace_.pdmPage_->hide();
        }
        return *workspace_.pdmPage_;
    };
    team_ = new BuildingTeam(std::move(team), this);
#endif
    connect(workspace_.ribbon_, &QTabWidget::currentChanged, this, &BuildingController::ShowPanel);
    connect(&workspace_, &DesktopWorkspace::DocumentMutated, this, &BuildingController::Refresh);
}

BuildingController::~BuildingController() = default;

BuildingController* BuildingController::Of(const DesktopWorkspace& workspace) {
    return workspace.findChild<BuildingController*>(QStringLiteral("buildingController"), Qt::FindDirectChildrenOnly);
}

bool BuildingController::IsTabOpen() const {
    return workspace_.ribbon_->currentIndex() == index_;
}

bool BuildingController::IsPlanShown() const {
    return workspace_.viewport_ && plan_.IsShown(*workspace_.viewport_);
}

void BuildingController::BuildTab() {
    const auto large = [this](const char* name, const QString& text, const char* command, const QString& tip) -> QWidget* {
        return MakeLargeButton(&workspace_, workspace_.CommandItem(name, text, command, tip));
    };
    const auto item = [this](const char* name, const QString& text, const char* command, const QString& tip) {
        return workspace_.CommandItem(name, text, command, tip);
    };
    index_ = workspace_.ribbon_->addTab(
        MakeRibbonTab(
            workspace_.ribbon_,
            {{tr("Building"),
              {large("newBuildingButton", tr("New\nBuilding"), "bim.new", tr("Starts a building with empty levels or with an example")),
               MakeSmallButtons(&workspace_, {item("openBuildingButton", tr("Open Building"), "bim.open", tr("Reads an IFC file, or the walls of a DXF plan")),
                                              item("saveBuildingButton", tr("Save Building As"), "bim.save", tr("Saves IFC for other programs, all sheets as PDF, a plan as DXF, or a 3D model")),
                                              item("levelButton", tr("Level"), "bim.level", tr("Adds a level"))})}},
             {tr("Parts"),
              {large("buildingWallButton", tr("Wall"), "bim.wall", tr("Adds a wall between two points, or walls along the lines of a sketch")),
               large("openingButton", tr("Door or\nWindow"), "bim.opening", tr("Puts a door or a window into a wall")),
               large("floorButton", tr("Floor, Roof\nor Room"), "bim.floor", tr("Adds a floor, a flat roof, a ceiling or a room, as a rectangle or with the outline of a sketch")),
               large("slopedRoofButton", tr("Sloped\nRoof"), "bim.roof", tr("Adds a hip, gable or shed roof over the walls of a level or over an outline")),
               MakeSmallButtons(&workspace_, {item("columnButton", tr("Columns"), "bim.column", tr("Adds columns or footings, one or a grid of them")),
                                              item("buildingBeamButton", tr("Beam"), "bim.beam", tr("Adds a beam between two points")),
                                              item("stairButton", tr("Stair"), "bim.stair", tr("Adds a stair between two levels, straight or with a landing"))}),
               MakeSmallButtons(&workspace_, {item("rampButton", tr("Ramp"), "bim.ramp", tr("Adds a ramp along a line")),
                                              item("railingButton", tr("Railing"), "bim.railing", tr("Adds a railing along a line or on both sides of a stair")),
                                              item("glassWallButton", tr("Glass Wall"), "bim.glasswall", tr("Adds a wall of glass panes in frames"))}),
               large("ductButton", tr("Duct or\nPipe"), "bim.duct", tr("Adds a duct or a pipe between two points")),
               large("placedPartButton", tr("Place\nPart"), "bim.part", tr("Puts a part from a Spark Designer file or a STEP file into the building")),
               large("buildingTypesButton", tr("Types"), "bim.types", tr("Layers and sizes that many walls, floors, doors or other parts have in common"))}},
             {tr("Change"),
              {large("moveBuildingPartButton", tr("Move or\nTurn"), "bim.move", tr("Moves or turns the selected parts. They can also be dragged in the view")),
               MakeSmallButtons(&workspace_, {item("editBuildingPartButton", tr("Edit Part"), "bim.edit", tr("Changes the selected parts or the selected level of the building")),
                                              item("copyBuildingPartButton", tr("Copy Part"), "bim.copy", tr("Copies the selected parts, also in rows and to another level")),
                                              item("deleteBuildingPartButton", tr("Delete Part"), "bim.delete", tr("Deletes the selected parts or the selected level of the building"))}),
               large("buildingPlanButton", tr("Plan\nView"), "bim.plan", tr("Shows the selected level from above, cut open, or the view from before")),
               large("showBuildingButton", tr("Show"), "bim.show", tr("Which levels and trades of the building are in the picture"))}},
             {tr("Structure"),
              {large("frameCheckButton", tr("Frame\nCheck"), "bim.frame", tr("Calculates the forces, the bending and the use of all beams and columns")),
               MakeSmallButtons(&workspace_, {item("reinforcementButton", tr("Reinforcement"), "bim.reinforcement", tr("Puts steel bars into the selected beams, columns, floors and footings")),
                                              item("steelJointButton", tr("Steel Joint"), "bim.joint", tr("Adds a plate with bolts to the ends of a beam or the foot of a column"))})}},
             {tr("Services"),
              {large("equipmentButton", tr("Equipment"), "bim.equipment", tr("Adds air outlets, radiators, washbasins, sockets, lights and what feeds them")),
               MakeSmallButtons(&workspace_, {item("runSizesButton", tr("Sizes"), "bim.sizes", tr("Finds the sizes of ducts and pipes from what flows through them")),
                                              item("circuitsButton", tr("Circuits"), "bim.circuits", tr("Puts sockets, lights and machines on circuits with breakers and cables"))})}},
             {tr("Site"),
              {MakeSmallButtons(&workspace_, {item("terrainButton", tr("Terrain"), "bim.terrain", tr("The ground around the building, from four heights or from measured points")),
                                              item("propertyLineButton", tr("Property Line"), "bim.propertyline", tr("The border of the property, and how far walls must stay away from it")),
                                              item("locationButton", tr("Location"), "bim.location", tr("Where the building stands on the earth, for the sun and the climate"))})}},
             {tr("Results"),
              {large("buildingDrawingButton", tr("Building\nDrawing"), "bim.drawing", tr("Makes a drawing with dimensioned plans, elevations and sections of the building")),
               MakeSmallButtons(&workspace_, {item("schedulesButton", tr("Schedules"), "bim.schedules", tr("Lists of parts, doors, rooms, materials and types, to change them or save them for Excel")),
                                              item("checkBuildingButton", tr("Check"), "bim.check", tr("Lists faults in the model, and doors and stairs that are too small")),
                                              item("buildingStressButton", tr("Stress"), "bim.stress", tr("Calculates a first estimate of stress and bending in the structure"))}),
               large("energyButton", tr("Energy"), "bim.energy", tr("Heat that each room needs, its daylight and the heat of the sun"))}},
             {tr("Coordination"),
              {large("collisionsButton", tr("Collisions"), "bim.collisions", tr("Finds parts of different trades that run into each other or are too close")),
               MakeSmallButtons(&workspace_, {item("linkedBuildingsButton", tr("Linked Buildings"), "bim.links", tr("Shows the buildings of other files beside this one, such as the plan of the structural engineer")),
                                              item("designOptionsButton", tr("Design Options"), "bim.options", tr("Different solutions for one place, such as two plans of a kitchen")),
                                              item("compareBuildingButton", tr("Compare"), "bim.compare", tr("Shows what was added, changed and removed since an older version"))}),
               large("workTogetherButton", tr("Work\nTogether"), "bim.team", tr("Several people change one building, which is shared through Spark Vault")),
               MakeSmallButtons(&workspace_, {item("buildingIssuesButton", tr("Issues"), "bim.issues", tr("Notes about parts that have to be changed or decided, also as BCF files for other programs")),
                                              item("requirementsButton", tr("Requirements"), "bim.requirements", tr("Checks the building with an IDS file, which says what a customer wants to know about its parts"))})},
              true}}),
        DesktopWorkspace::tr("Building"));
}

void BuildingController::BuildPanel() {
    dock_ = new QDockWidget(DesktopWorkspace::tr("Building"), &workspace_);
    dock_->setObjectName(QStringLiteral("buildingDock"));
    dock_->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
    panel_ = new BuildingPanel(dock_);
    dock_->setWidget(panel_);
    workspace_.addDockWidget(Qt::RightDockWidgetArea, dock_);
    dock_->hide();
    // Each of these can open a panel, so an open one closes first, as for the buttons of the ribbon.
    const auto later = [this](const char* command) {
        return [this, id = std::string(command)]() { ParameterDialog::RunCommand(this, [this, id]() { Run(id); }); };
    };
    connect(panel_, &BuildingPanel::EditWanted, this, later("bim.edit"));
    connect(panel_, &BuildingPanel::CopyWanted, this, later("bim.copy"));
    connect(panel_, &BuildingPanel::DeleteWanted, this, later("bim.delete"));
    connect(panel_, &BuildingPanel::Selected, this, &BuildingController::SelectAll);
    connect(panel_, &BuildingPanel::LevelShown, this, [this](const std::string& id, bool isShown) {
        if (isShown) {
            hiddenLevels_.erase(id);
        } else {
            hiddenLevels_.insert(id);
        }
        Draw();
    });
}

void BuildingController::ShowPanel() {
    dock_->setVisible(workspace_.ribbon_->currentIndex() == index_);
    drag_->ShowEnds();
}

void BuildingController::Read() {
    if (!record_.Read(workspace_.session_.Record(bim::kBuildingRecord))) {
        return;
    }
    isShown_ = false;
    if (!record_.Error().empty()) {
        workspace_.Refuse(tr("The building in this document could not be read: %1").arg(QString::fromStdString(record_.Error())));
    }
    const auto& building = record_.Building();
    std::erase_if(selected_, [&](const auto& id) { return !building || (!building->FindElement(id) && !building->FindLevel(id)); });
}

const IfcDocument* BuildingController::Building() {
    Read();
    return record_.Building() ? &*record_.Building() : nullptr;
}

void BuildingController::Refresh() {
    const bool isNewView = view_ != workspace_.viewport_;
    Read();
    if (isNewView) {
        ConnectView();
    }
    if (!isShown_ || showsTrial_ || (record_.Building() && coordination_->IsNew()) || (isNewView && record_.Building())) {
        isShown_ = true;
        panel_->Show(record_.Building() ? &*record_.Building() : nullptr, hiddenLevels_);
        panel_->Select(selected_);
        Draw();
    }
}

void BuildingController::ConnectView() {
    view_ = workspace_.viewport_;
    drag_->SetView(view_);
    if (view_) {
        connect(view_, &viewport::ViewportWidget::ColoredPartClicked, this, &BuildingController::ClickedInView, Qt::UniqueConnection);
        connect(view_, &viewport::ViewportWidget::ColoredPartsInWindow, this, &BuildingController::DraggedWindow, Qt::UniqueConnection);
        connect(view_, &viewport::ViewportWidget::SelectionChanged, this, &BuildingController::BodySelected, Qt::UniqueConnection);
    }
}

void BuildingController::Draw() {
    showsTrial_ = false;
    if (const auto& building = record_.Building()) {
        const auto shown = coordination_->Shown(*building);
        BuildingPicture::Filter filter{hiddenLevels_, hiddenTrades_};
        if (showsCollisions_) {
            filter.collisions = coordination_->OpenCollisions(shown);
        }
        parts_ = picture_.Draw(shown, filter);
    } else {
        parts_.reset();
        picture_.Clear();
    }
    ShowInView();
}

std::shared_ptr<const RenderBuilding> BuildingController::ForPictures() {
    Refresh();
    if (!record_.Building()) {
        forPictures_.reset();
    } else if (!forPictures_ || picturedParts_ != parts_) { // The parts are drawn again after each change.
        forPictures_ = MakeRenderBuilding(coordination_->Shown(*record_.Building()), {hiddenLevels_, hiddenTrades_});
        picturedParts_ = parts_;
    }
    return forPictures_;
}

void BuildingController::ShowTrial(const IfcDocument& building, std::optional<std::map<std::string, bim::PartColor>> colors) {
    if (workspace_.viewport_) {
        parts_ = picture_.Draw(building, {hiddenLevels_, hiddenTrades_, {}, std::move(colors)}); // To look for collisions takes too long here.
        showsTrial_ = true;
        workspace_.viewport_->SetColoredParts({parts_, selected_});
    }
}

BuildingCoordination::Host BuildingController::CoordinationHost() {
    BuildingCoordination::Host host;
    host.window = &workspace_;
    host.building = [this]() { return Building(); };
    host.store = [this](IfcDocument building, const QString& message) {
        const bool isStored = Store(std::move(building), message);
        Refresh();
        return isStored;
    };
    host.record = [this]() { return workspace_.session_.Record(bim::kCoordinationRecord); };
    host.setRecord = [this](std::string text, const QString& message) {
        return workspace_.Report(workspace_.session_.SetRecord(bim::kCoordinationRecord, std::move(text)), message);
    };
    host.selected = [this]() { return selected_; };
    host.select = [this](std::vector<std::string> ids) { SelectAll(std::move(ids)); };
    host.redraw = [this]() { Draw(); };
    host.showCompared = [this](const IfcDocument& building, std::map<std::string, bim::PartColor> colors) { ShowTrial(building, std::move(colors)); };
    host.addIssue = [this](const QString& title, const QString& text, std::vector<std::string> parts) { return AddIssue(title, "Clash", text, std::move(parts)); };
    host.document = [this]() { return workspace_.documentPath_; };
    host.dwgProgram = [this]() { return workspace_.DwgProgram(); };
    host.evaluator = [this]() { return workspace_.FormulaEvaluator(); };
    host.refuse = [this](const QString& reason) { workspace_.Refuse(reason); };
    return host;
}

void BuildingController::ShowInView() {
    if (workspace_.viewport_) {
        workspace_.viewport_->SetColoredParts({parts_, selected_});
        drag_->ShowEnds();
    }
}

std::vector<std::string> BuildingController::ShownSelection() const {
    std::vector<std::string> out;
    std::copy_if(selected_.begin(), selected_.end(), std::back_inserter(out), [this](const auto& id) {
        return parts_ && std::any_of(parts_->begin(), parts_->end(), [&](const auto& part) { return part->id == id; });
    });
    return out;
}

void BuildingController::SelectAll(std::vector<std::string> ids) {
    const auto* building = Building();
    if (ids.size() > 1 && building) { // A level is only selected alone.
        std::erase_if(ids, [&](const auto& id) { return building->FindLevel(id).has_value(); });
    }
    if (selected_ != ids) {
        selected_ = std::move(ids);
        panel_->Select(selected_);
        ShowInView();
    }
}

void BuildingController::ClickedInView(const std::string& id, bool add) {
    if (bim::IsLinkedPart(id)) {
        emit workspace_.StatusMessage(tr("This part is in the linked building %1. Open that file to change it.").arg(coordination_->FileOf(id)));
        return;
    }
    auto ids = add ? selected_ : std::vector<std::string>{};
    if (!id.empty() && std::erase(ids, id) == 0) {
        ids.push_back(id);
    }
    SelectAll(std::move(ids));
    if (selected_.size() > 1) {
        emit workspace_.StatusMessage(tr("%1 parts are selected.").arg(selected_.size()));
    } else if (const auto part = record_.Building() ? record_.Building()->FindElement(SelectedPart()) : std::nullopt) {
        emit workspace_.StatusMessage(tr("%1 (%2)").arg(QString::fromStdString(part->name), BuildingForms::Tr(bim::KindName(part->type))));
    }
}

void BuildingController::DraggedWindow(const std::vector<std::string>& ids, bool add) {
    auto all = add ? selected_ : std::vector<std::string>{};
    const std::set<std::string> known(all.begin(), all.end());
    std::copy_if(ids.begin(), ids.end(), std::back_inserter(all), [&](const auto& id) { return !known.contains(id) && !bim::IsLinkedPart(id); });
    SelectAll(std::move(all));
    if (!selected_.empty()) {
        emit workspace_.StatusMessage(tr("%1 parts are selected.").arg(selected_.size()));
    }
}

void BuildingController::BodySelected(const viewport::SelectionInfo& item) {
    if (item.kind != viewport::SelectionKind::None) {
        Select({});
    }
}

bool BuildingController::Store(IfcDocument building, const QString& message) {
    bim::UpdateShapes(building);
    if (const auto* before = Building()) {
        const auto place = bim::SharedPlaceOf(*before);
        const auto problem = place ? bim::ProblemOfChange(*before, building, place->person) : std::string();
        if (!problem.empty()) {
            workspace_.Refuse(QString::fromStdString(problem));
            if (showsTrial_) {
                Draw();
            }
            return false;
        }
    }
    return StoreFreely(std::move(building), message);
}

bool BuildingController::StoreFreely(IfcDocument building, const QString& message) {
    const bool isStored = workspace_.Report(workspace_.session_.SetRecord(bim::kBuildingRecord, record_.Write(std::move(building))), message);
    if (showsTrial_) {
        Draw(); // Nothing has changed.
    }
    return isStored;
}

BuildingForms BuildingController::Forms() {
    BuildingForms::Host host{&workspace_, workspace_.FormulaEvaluator()};
    host.refuse = [this](const QString& reason) { workspace_.Refuse(reason); };
    host.byTouch = workspace_.byTouch_;
    if (workspace_.viewport_) {
        host.view = workspace_.viewport_;
        host.show = [this](const IfcDocument* trial) {
            if (trial) {
                ShowTrial(coordination_->Shown(*trial), {});
            } else {
                Draw();
            }
        };
    }
    const auto features = workspace_.session_.ListFeatures();
    for (const auto& sketch : viewport::CaptureSketches(workspace_.session_)) {
        BuildingForms::Sketch out;
        const auto feature = std::find_if(features.begin(), features.end(), [&](const auto& each) { return each.id == sketch.id; });
        out.name = feature == features.end() ? QString::fromStdString(sketch.id) : QString::fromStdString(feature->name);
        std::vector<bim::FlatLine> all; // Those of a curve are short.
        for (const auto& line : sketch.lines) {
            for (std::size_t i = 1; i < line.size(); ++i) {
                const bim::Vec3 from{line[i - 1].x / 1000.0, line[i - 1].y / 1000.0, 0.0};
                const bim::Vec3 to{line[i].x / 1000.0, line[i].y / 1000.0, 0.0};
                all.push_back({from, to});
                if (std::hypot(to.x - from.x, to.y - from.y) > 0.05) { // Not those that stand upright
                    out.lines.push_back({from, to});
                }
            }
        }
        out.outline = bim::OutlinesFrom(all);
        if (!out.lines.empty() || !out.outline.empty()) {
            host.sketches.push_back(std::move(out));
        }
    }
    return BuildingForms(std::move(host));
}

std::string BuildingController::LevelInUse() const {
    const auto part = record_.Building() ? record_.Building()->FindElement(SelectedPart()) : std::nullopt;
    return part ? part->levelGlobalId : SelectedPart();
}

void BuildingController::Run(const std::string& id) {
    workspace_.FinishTools();
    Refresh();
    if (!record_.Building() && record_.HasText()) {
        workspace_.Refuse(tr("The building in this document could not be read, so it stays as it is."));
        return;
    }
    if (workspace_.ribbon_->currentIndex() != index_) {
        workspace_.GoToTab(index_);
    }
    if (id == "bim.new") {
        New();
        return;
    }
    if (id == "bim.open") {
        Open();
        return;
    }
    if (id == "bim.team") { // One can join a building without having one.
        WorkTogether();
        return;
    }
    if (!record_.Building()) {
        workspace_.Refuse(tr("There is no building yet. Choose New Building or Open Building first."));
        return;
    }
    static const std::map<std::string, void (BuildingController::*)()> kCommands{
        {"bim.save", &BuildingController::Save},           {"bim.edit", &BuildingController::Edit},
        {"bim.copy", &BuildingController::Copy},           {"bim.delete", &BuildingController::Delete},
        {"bim.move", &BuildingController::Move},           {"bim.plan", &BuildingController::ShowPlan},
        {"bim.show", &BuildingController::ShowWhat},       {"bim.location", &BuildingController::EditLocation},
        {"bim.check", &BuildingController::ShowChecks},    {"bim.schedules", &BuildingController::ShowSchedules},
        {"bim.stress", &BuildingController::CalculateStress}, {"bim.types", &BuildingController::EditTypes},
        {"bim.drawing", &BuildingController::MakeDrawing}, {"bim.frame", &BuildingController::CheckFrame},
        {"bim.reinforcement", &BuildingController::EditReinforcement}, {"bim.joint", &BuildingController::EditJoint},
        {"bim.sizes", &BuildingController::SizeRuns},      {"bim.circuits", &BuildingController::MakeCircuits},
        {"bim.energy", &BuildingController::ShowEnergy},
        {"bim.issues", &BuildingController::ShowIssues},   {"bim.requirements", &BuildingController::CheckRequirements}};
    static const std::map<std::string, void (BuildingCoordination::*)()> kTogether{{"bim.collisions", &BuildingCoordination::ShowCollisions},
                                                                                   {"bim.links", &BuildingCoordination::ShowLinks},
                                                                                   {"bim.options", &BuildingCoordination::ShowOptions},
                                                                                   {"bim.compare", &BuildingCoordination::Compare}};
    if (const auto together = kTogether.find(id); together != kTogether.end()) {
        (coordination_->*together->second)();
    } else if (const auto command = kCommands.find(id); command != kCommands.end()) {
        (this->*command->second)();
    } else {
        Add(id);
    }
}

bool BuildingController::Replace(IfcDocument building, const QString& message) {
    hiddenLevels_.clear();
    const bool isStored = Store(std::move(building), message);
    if (isStored && workspace_.viewport_) {
        Refresh();
        workspace_.viewport_->FitAll();
        if (!workspace_.viewport_->VisibleBox()) { // Room for the first walls
            workspace_.viewport_->RestoreCameraState(ForFirstWalls(workspace_.viewport_->CaptureCameraState()));
        }
    }
    return isStored;
}

void BuildingController::New() {
    IfcDocument building;
    if (Forms().AskNew(building, record_.Building().has_value())) {
        Replace(std::move(building), tr("Started a building. Wall, Door or Window and the others add its parts."));
    }
}

void BuildingController::Open() {
    const auto program = workspace_.DwgProgram();
    const QString kinds = program.empty() ? tr("Buildings and plans (*.ifc *.dxf)") : tr("Buildings and plans (*.ifc *.dxf *.dwg)");
    const QString file = files::OpenFileName(ParameterDialog::HostOr(&workspace_), tr("Open Building"), {}, kinds);
    if (file.isEmpty()) {
        return;
    }
    if (record_.Building() && QMessageBox::question(ParameterDialog::HostOr(&workspace_), tr("Open Building"),
                                           tr("This takes the place of the building in this document. Undo brings it back.")) != QMessageBox::Yes) {
        return;
    }
    const PickedFile picked(file);
    if (!picked.Error().isEmpty()) {
        workspace_.Refuse(picked.Error());
        return;
    }
    const std::filesystem::path path(picked.ReadablePath().toStdU16String());
    bim::Result<IfcDocument> read;
    if (!RunInBackground(&workspace_, tr("Open Building"), tr("Reading %1…").arg(ShownFile(file)), QStringLiteral("buildingProgress"),
                         [&](const std::atomic<bool>&) { read = bim_engines::OpenBuilding(path, program); })) {
        return;
    }
    if (!read) {
        workspace_.Refuse(tr("%1 could not be opened: %2").arg(ShownFile(file), QString::fromStdString(read.error)));
        return;
    }
    if (Replace(read.value, tr("Opened a building with %1 parts.").arg(read.value.Elements().size())) && !read.value.ImportNotes().empty()) {
        QStringList notes;
        for (const auto& note : read.value.ImportNotes()) {
            notes << QString::fromStdString(note);
        }
        QMessageBox box(QMessageBox::Information, tr("Open Building"), tr("Some of the file could not be read."), QMessageBox::Ok, ParameterDialog::HostOr(&workspace_));
        box.setObjectName(QStringLiteral("buildingNotes"));
        box.setInformativeText(notes.mid(0, 8).join(QLatin1Char('\n')));
        box.setDetailedText(notes.join(QLatin1Char('\n')));
        box.exec();
    }
}

void BuildingController::Save() {
    QStringList filters;
    for (const auto& format : bim_engines::BuildingFormats()) {
        filters << QStringLiteral("%1 (*%2)").arg(QString::fromStdString(format.title), QString::fromStdString(format.extension));
    }
    const QString name = record_.Building()->ProjectName().empty() ? tr("Building") : QString::fromStdString(record_.Building()->ProjectName());
    const QString file = files::SaveFileName(ParameterDialog::HostOr(&workspace_), tr("Save Building As"), name + QStringLiteral(".ifc"), filters.join(QStringLiteral(";;")));
    if (file.isEmpty()) {
        return;
    }
    const auto building = coordination_->Counted(*record_.Building());
    const auto written = WritePickedFile(file, [&building](const std::filesystem::path& path) {
        const auto saved = bim_engines::SaveBuilding(building, path);
        return saved ? kernel::Result<bool>::Success(true) : kernel::Result<bool>::Failure(saved.error);
    });
    if (!written) {
        workspace_.Refuse(tr("%1 could not be written: %2").arg(ShownFile(file), QString::fromStdString(written.error)));
        return;
    }
    emit workspace_.StatusMessage(tr("Saved %1").arg(ShownFile(file)));
}

void BuildingController::Add(const std::string& command) {
    using Ask = bool (BuildingForms::*)(IfcDocument&, const std::string&, std::string&);
    static const std::map<std::string, Ask> kParts{{"bim.wall", &BuildingForms::AskWall},   {"bim.floor", &BuildingForms::AskFloor},
                                                   {"bim.column", &BuildingForms::AskColumn}, {"bim.beam", &BuildingForms::AskBeam},
                                                   {"bim.stair", &BuildingForms::AskStair}, {"bim.duct", &BuildingForms::AskDuct},
                                                   {"bim.roof", &BuildingForms::AskRoof},   {"bim.ramp", &BuildingForms::AskRamp},
                                                   {"bim.railing", &BuildingForms::AskRailing}, {"bim.glasswall", &BuildingForms::AskGlassWall},
                                                   {"bim.part", &BuildingForms::AskPlacedPart}, {"bim.equipment", &BuildingForms::AskEquipment}};
    auto building = *record_.Building();
    const auto count = [&building]() { return std::count_if(building.Elements().begin(), building.Elements().end(), [](const auto& each) { return !bim::IsDetail(each); }); };
    const auto before = count();
    auto forms = Forms();
    std::string id;
    bool isAdded = false;
    if (command == "bim.level") {
        isAdded = forms.AskLevel(building, id);
    } else if (command == "bim.terrain") {
        isAdded = forms.AskTerrain(building, id);
    } else if (command == "bim.propertyline") {
        isAdded = forms.AskPropertyLine(building, id);
    } else if (building.Levels().empty()) {
        workspace_.Refuse(tr("Add a level first."));
    } else if (command == "bim.opening") {
        if (std::none_of(building.Elements().begin(), building.Elements().end(), BuildingForms::TakesOpenings)) {
            workspace_.Refuse(tr("Add a straight wall first."));
            return;
        }
        id = SelectedPart();
        isAdded = forms.AskOpening(building, id);
    } else if (const auto part = kParts.find(command); part != kParts.end()) {
        isAdded = (forms.*part->second)(building, LevelInUse(), id);
    }
    if (isAdded) {
        const auto level = building.FindLevel(id);
        const auto part = building.FindElement(id);
        const auto name = QString::fromStdString(level ? level->name : part ? part->name : std::string());
        const auto more = count() - before;
        if (Store(std::move(building), more > 1 ? tr("Added %1 parts. The last one is %2.").arg(more).arg(name) : tr("Added %1.").arg(name))) {
            Select(id);
        }
    }
}

std::vector<std::string> BuildingController::PartsToChange() {
    if (selected_.empty() || !record_.Building()->FindElement(selected_.front())) {
        workspace_.Refuse(tr("Click a part of the building first."));
        return {};
    }
    return selected_;
}

void BuildingController::WorkTogether() {
    if (team_) {
#ifdef SPARK3D_HAS_PDM
        team_->Show();
#endif
    } else {
        workspace_.Refuse(tr("Working together needs Spark Vault, which this version of Spark Designer does not have."));
    }
}

void BuildingController::EditLocation() {
    auto building = *record_.Building();
    if (Forms().AskLocation(building)) {
        Store(std::move(building), tr("Changed the location."));
    }
}

void BuildingController::Edit() {
    auto building = *record_.Building();
    std::string id = SelectedPart();
    const bool isLevel = building.FindLevel(id).has_value();
    if (!isLevel && PartsToChange().empty()) {
        return;
    }
    auto forms = Forms();
    if (isLevel ? forms.AskLevel(building, id) : selected_.size() > 1 ? forms.AskEditAll(building, selected_) : forms.AskEdit(building, id)) {
        Store(std::move(building), tr("Changed the building."));
    }
}

void BuildingController::Move() {
    auto building = *record_.Building();
    if (const auto ids = PartsToChange(); !ids.empty() && Forms().AskMove(building, ids)) {
        Store(std::move(building), tr("Moved it."));
    }
}

void BuildingController::Copy() {
    auto building = *record_.Building();
    if (auto ids = PartsToChange(); !ids.empty() && Forms().AskCopy(building, ids) && Store(std::move(building), tr("Made %1 copies.").arg(ids.size()))) {
        SelectAll(std::move(ids));
    }
}

void BuildingController::Delete() {
    auto building = *record_.Building();
    if (const auto level = building.FindLevel(SelectedPart())) {
        const auto parts = std::count_if(building.Elements().begin(), building.Elements().end(), [&](const auto& each) { return each.levelGlobalId == level->globalId; });
        if (parts > 0) {
            workspace_.Refuse(tr("%1 still has %2 parts. Delete them first, or move them to another level.").arg(QString::fromStdString(level->name)).arg(parts));
            return;
        }
        building.RemoveLevel(level->globalId);
    } else {
        const auto ids = PartsToChange();
        if (ids.empty()) {
            return;
        }
        for (const auto& id : ids) {
            building.RemoveElement(id); // A door may be gone with its wall already.
        }
    }
    Store(std::move(building), tr("Deleted it. Undo brings it back."));
}

void BuildingController::ShowPlan() {
    auto level = record_.Building()->FindLevel(LevelInUse());
    if (!level && !record_.Building()->Levels().empty()) {
        level = record_.Building()->Levels().front();
    }
    if (!level || !workspace_.viewport_) {
        workspace_.Refuse(tr("Add a level first."));
    } else if (plan_.Toggle(*workspace_.viewport_, level->elevationMeters)) {
        emit workspace_.StatusMessage(tr("Plan of %1. Plan View again goes back.").arg(QString::fromStdString(level->name)));
    }
}

void BuildingController::ShowWhat() {
    ParameterDialog panel(tr("Show"), ParameterDialog::HostOr(&workspace_));
    auto* levels = panel.AddList(QStringLiteral("levels"), tr("Levels:"), false);
    for (const auto& level : record_.Building()->Levels()) {
        auto* item = new QListWidgetItem(QString::fromStdString(level.name), levels);
        item->setCheckState(hiddenLevels_.contains(level.globalId) ? Qt::Unchecked : Qt::Checked);
    }
    auto* trades = panel.AddList(QStringLiteral("trades"), tr("Trades:"), false);
    for (const auto trade : kTrades) {
        auto* item = new QListWidgetItem(BuildingForms::TradeName(trade), trades);
        item->setCheckState(hiddenTrades_.contains(trade) ? Qt::Unchecked : Qt::Checked);
    }
    auto* phase = panel.AddChoice(QStringLiteral("phase"), tr("Phase:"), {tr("All parts"), tr("As it was"), tr("As it was, with what is torn down"), tr("When finished")});
    phase->setCurrentIndex(static_cast<int>(coordination_->Phase()));
    auto* collisions = panel.AddCheck(QStringLiteral("collisions"), tr("Collisions in red"), showsCollisions_);
    if (!panel.Run()) {
        return;
    }
    hiddenLevels_.clear();
    for (int i = 0; i < levels->count(); ++i) {
        if (levels->item(i)->checkState() != Qt::Checked) {
            hiddenLevels_.insert(record_.Building()->Levels()[static_cast<std::size_t>(i)].globalId);
        }
    }
    hiddenTrades_.clear();
    for (int i = 0; i < trades->count(); ++i) {
        if (trades->item(i)->checkState() != Qt::Checked) {
            hiddenTrades_.insert(kTrades[static_cast<std::size_t>(i)]);
        }
    }
    coordination_->SetPhase(static_cast<bim::PhaseView>(phase->currentIndex()));
    showsCollisions_ = collisions->isChecked();
    panel_->Show(&*record_.Building(), hiddenLevels_);
    Draw();
}

} // namespace spark3d::ui::desktop
