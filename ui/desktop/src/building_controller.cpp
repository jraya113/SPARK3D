// The Building tab: what the document keeps, and its picture. Its checks and lists are in building_results.cpp.
#include "building_controller.hpp"

#include "background_work.hpp"
#include "building_panel.hpp"
#include "file_dialogs.hpp"
#include "formula_reader.hpp"
#include "parameter_dialog.hpp"
#include "picked_file.hpp"
#include "ribbon_builder.hpp"
#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/element_shape.hpp"
#include "spark3d/bim/scene_model.hpp"
#include "spark3d/bim_engines/building_files.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"
#include "spark3d/viewport/model_scene.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QCheckBox>
#include <QDockWidget>
#include <QListWidget>
#include <QMessageBox>
#include <QTabWidget>

#include <algorithm>
#include <cmath>
#include <map>
#include <utility>

namespace spark3d::ui::desktop {

using bim::IfcDocument;
using bim::IfcDiscipline;

namespace {

constexpr float kMm = 1000.0F; // In a meter

std::vector<viewport::ColoredPart> PartsOf(const bim::RenderScene& scene) {
    std::vector<viewport::ColoredPart> out;
    out.reserve(scene.nodes.size());
    for (const auto& node : scene.nodes) {
        viewport::ColoredPart part;
        part.id = node.globalId;
        const auto shade = [](float value) { return static_cast<std::uint8_t>(std::lround(255.0F * std::clamp(value, 0.0F, 1.0F))); };
        part.color = {shade(node.color.r), shade(node.color.g), shade(node.color.b)};
        part.opacity = node.color.a;
        part.points.reserve(node.vertices.size());
        // The sides of a door or a window would lie in the sides of its opening. A gap keeps them from flickering.
        const bool fillsOpening = node.type == bim::IfcElementType::Door || node.type == bim::IfcElementType::Window;
        const auto inside = [fillsOpening](double at, double low, double high) {
            constexpr double kGap = 0.001;
            return fillsOpening && high - low > 4.0 * kGap ? std::clamp(at, low + kGap, high - kGap) : at;
        };
        const auto& box = node.clippedBounds;
        for (const auto& vertex : node.vertices) {
            const bim::Vec3 p{inside(vertex.position.x, box.min.x, box.max.x), inside(vertex.position.y, box.min.y, box.max.y),
                              inside(vertex.position.z, box.min.z, box.max.z)};
            part.points.push_back({static_cast<float>(p.x) * kMm, static_cast<float>(p.y) * kMm, static_cast<float>(p.z) * kMm});
        }
        for (std::size_t i = 0; i + 2 < node.indices.size(); i += 3) {
            part.triangles.push_back({node.indices[i], node.indices[i + 1], node.indices[i + 2]});
        }
        out.push_back(std::move(part));
    }
    return out;
}

constexpr IfcDiscipline kTrades[] = {IfcDiscipline::Architecture, IfcDiscipline::Structure, IfcDiscipline::MEP, IfcDiscipline::Site};

QString NameOf(IfcDiscipline trade) {
    switch (trade) {
    case IfcDiscipline::Architecture: return BuildingForms::Tr("Architecture");
    case IfcDiscipline::Structure: return BuildingForms::Tr("Structure");
    case IfcDiscipline::MEP: return BuildingForms::Tr("Ducts and pipes");
    case IfcDiscipline::Site: return BuildingForms::Tr("Site");
    }
    return {};
}

} // namespace

BuildingController::BuildingController(DesktopWorkspace& workspace) : QObject(&workspace), workspace_(workspace) {
    setObjectName(QStringLiteral("buildingController"));
    BuildTab();
    BuildPanel();
    connect(workspace_.ribbon_, &QTabWidget::currentChanged, this, &BuildingController::ShowPanel);
    connect(&workspace_, &DesktopWorkspace::DocumentMutated, this, &BuildingController::Refresh);
}

BuildingController::~BuildingController() = default;

BuildingController* BuildingController::Of(const DesktopWorkspace& workspace) {
    return workspace.findChild<BuildingController*>(QStringLiteral("buildingController"), Qt::FindDirectChildrenOnly);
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
               large("floorButton", tr("Floor, Roof\nor Room"), "bim.floor", tr("Adds a rectangular floor, flat roof or room")),
               MakeSmallButtons(&workspace_, {item("columnButton", tr("Columns"), "bim.column", tr("Adds columns or footings, one or a grid of them")),
                                              item("buildingBeamButton", tr("Beam"), "bim.beam", tr("Adds a beam between two points")),
                                              item("stairButton", tr("Stair"), "bim.stair", tr("Adds a straight stair between two levels"))}),
               large("ductButton", tr("Duct or\nPipe"), "bim.duct", tr("Adds a duct or a pipe between two points"))}},
             {tr("Change"),
              {MakeSmallButtons(&workspace_, {item("editBuildingPartButton", tr("Edit Part"), "bim.edit", tr("Changes the selected part or level of the building")),
                                              item("copyBuildingPartButton", tr("Copy Part"), "bim.copy", tr("Copies the selected part, also to another level")),
                                              item("deleteBuildingPartButton", tr("Delete Part"), "bim.delete", tr("Deletes the selected part or level of the building"))}),
               large("showBuildingButton", tr("Show"), "bim.show", tr("Which levels and trades of the building are in the picture"))}},
             {tr("Results"),
              {large("collisionsButton", tr("Collisions"), "bim.collisions", tr("Finds ducts and pipes that run through walls, floors and beams")),
               MakeSmallButtons(&workspace_, {item("schedulesButton", tr("Schedules"), "bim.schedules", tr("Lists what the building is made of, with volumes")),
                                              item("checkBuildingButton", tr("Check"), "bim.check", tr("Lists faults in the model, and doors and stairs that are too small")),
                                              item("buildingStressButton", tr("Stress"), "bim.stress", tr("Calculates a first estimate of stress and bending in the structure"))})},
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
    connect(panel_, &BuildingPanel::Selected, this, &BuildingController::Select);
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
}

void BuildingController::Read() {
    auto text = workspace_.session_.Record(bim::kBuildingRecord);
    if (text == text_) {
        return;
    }
    text_ = std::move(text);
    isShown_ = false;
    building_.reset();
    if (!text_.empty()) {
        auto read = IfcDocument::ParseIfc4(text_);
        if (read) {
            building_ = std::move(read.value);
        } else {
            workspace_.Refuse(tr("The building in this document could not be read: %1").arg(QString::fromStdString(read.error)));
        }
    }
    if (!building_ || (!building_->FindElement(selected_) && !building_->FindLevel(selected_))) {
        selected_.clear();
    }
}

const IfcDocument* BuildingController::Building() {
    Read();
    return building_ ? &*building_ : nullptr;
}

void BuildingController::Refresh() {
    const std::string before = text_;
    const bool isNewView = view_ != workspace_.viewport_;
    Read();
    if (isNewView && workspace_.viewport_) {
        view_ = workspace_.viewport_;
        connect(view_, &viewport::ViewportWidget::ColoredPartClicked, this, &BuildingController::ClickedInView, Qt::UniqueConnection);
        connect(view_, &viewport::ViewportWidget::SelectionChanged, this, &BuildingController::BodySelected, Qt::UniqueConnection);
    }
    if (!isShown_ || (isNewView && building_)) {
        isShown_ = true;
        panel_->Show(building_ ? &*building_ : nullptr, hiddenLevels_);
        panel_->Select(selected_);
        Draw();
    }
}

void BuildingController::Draw() {
    if (building_) {
        bim::BimViewerSession session(*building_);
        for (const auto& level : hiddenLevels_) {
            session.SetLevelVisible(level, false);
        }
        for (const auto trade : hiddenTrades_) {
            session.SetDisciplineVisible(trade, false);
        }
        session.SetHighlightClashes(showsCollisions_);
        parts_ = std::make_shared<const std::vector<viewport::ColoredPart>>(PartsOf(session.BuildRenderScene()));
    } else {
        parts_.reset();
    }
    ShowInView();
}

void BuildingController::ShowInView() {
    if (workspace_.viewport_) {
        workspace_.viewport_->SetColoredParts({parts_, selected_.empty() ? std::vector<std::string>{} : std::vector{selected_}});
    }
}

void BuildingController::Select(const std::string& id) {
    if (selected_ != id) {
        selected_ = id;
        panel_->Select(id);
        ShowInView();
    }
}

void BuildingController::ClickedInView(const std::string& id) {
    Select(id);
    if (const auto part = building_ ? building_->FindElement(id) : std::nullopt) {
        emit workspace_.StatusMessage(tr("%1 (%2)").arg(QString::fromStdString(part->name), BuildingForms::Tr(bim::KindName(part->type))));
    }
}

void BuildingController::BodySelected(const viewport::SelectionInfo& item) {
    if (item.kind != viewport::SelectionKind::None) {
        Select({});
    }
}

bool BuildingController::Store(const IfcDocument& building, const QString& message) {
    auto text = building.SerializeIfc4();
    if (!text) {
        workspace_.Refuse(QString::fromStdString(text.error));
        return false;
    }
    return workspace_.Report(workspace_.session_.SetRecord(bim::kBuildingRecord, std::move(text.value)), message);
}

BuildingForms BuildingController::Forms() {
    BuildingForms::Host host{&workspace_, workspace_.FormulaEvaluator(), {}};
    const auto features = workspace_.session_.ListFeatures();
    for (const auto& sketch : viewport::CaptureSketches(workspace_.session_)) {
        BuildingForms::Sketch out;
        const auto feature = std::find_if(features.begin(), features.end(), [&](const auto& each) { return each.id == sketch.id; });
        out.name = feature == features.end() ? QString::fromStdString(sketch.id) : QString::fromStdString(feature->name);
        for (const auto& line : sketch.lines) {
            for (std::size_t i = 1; i < line.size(); ++i) {
                const bim::Vec3 from{line[i - 1].x / 1000.0, line[i - 1].y / 1000.0, 0.0};
                const bim::Vec3 to{line[i].x / 1000.0, line[i].y / 1000.0, 0.0};
                if (std::hypot(to.x - from.x, to.y - from.y) > 0.05) { // Not those that stand upright
                    out.lines.push_back({from, to});
                }
            }
        }
        if (!out.lines.empty()) {
            host.sketches.push_back(std::move(out));
        }
    }
    return BuildingForms(std::move(host));
}

std::string BuildingController::LevelInUse() const {
    const auto part = building_ ? building_->FindElement(selected_) : std::nullopt;
    return part ? part->levelGlobalId : selected_;
}

void BuildingController::Run(const std::string& id) {
    workspace_.FinishTools();
    Refresh();
    if (!building_ && !text_.empty()) {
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
    if (!building_) {
        workspace_.Refuse(tr("There is no building yet. Choose New Building or Open Building first."));
        return;
    }
    static const std::map<std::string, void (BuildingController::*)()> kCommands{
        {"bim.save", &BuildingController::Save},           {"bim.edit", &BuildingController::Edit},
        {"bim.copy", &BuildingController::Copy},           {"bim.delete", &BuildingController::Delete},
        {"bim.show", &BuildingController::ShowWhat},       {"bim.collisions", &BuildingController::ShowCollisions},
        {"bim.check", &BuildingController::ShowChecks},    {"bim.schedules", &BuildingController::ShowSchedules},
        {"bim.stress", &BuildingController::CalculateStress}};
    if (const auto command = kCommands.find(id); command != kCommands.end()) {
        (this->*command->second)();
    } else {
        Add(id);
    }
}

void BuildingController::New() {
    IfcDocument building;
    if (Forms().AskNew(building, building_.has_value())) {
        hiddenLevels_.clear();
        Store(building, tr("Started a building. Wall, Door or Window and the others add its parts."));
    }
}

void BuildingController::Open() {
    const QString file = files::OpenFileName(ParameterDialog::HostOr(&workspace_), tr("Open Building"), {}, tr("Buildings and plans (*.ifc *.dxf)"));
    if (file.isEmpty()) {
        return;
    }
    if (building_ && QMessageBox::question(ParameterDialog::HostOr(&workspace_), tr("Open Building"),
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
                         [&](const std::atomic<bool>&) { read = bim_engines::OpenBuilding(path); })) {
        return;
    }
    if (!read) {
        workspace_.Refuse(tr("%1 could not be opened: %2").arg(ShownFile(file), QString::fromStdString(read.error)));
        return;
    }
    hiddenLevels_.clear();
    if (Store(read.value, tr("Opened a building with %1 parts.").arg(read.value.Elements().size())) && !read.value.ImportNotes().empty()) {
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
    const QString name = building_->ProjectName().empty() ? tr("Building") : QString::fromStdString(building_->ProjectName());
    const QString file = files::SaveFileName(ParameterDialog::HostOr(&workspace_), tr("Save Building As"), name + QStringLiteral(".ifc"), filters.join(QStringLiteral(";;")));
    if (file.isEmpty()) {
        return;
    }
    const auto written = WritePickedFile(file, [this](const std::filesystem::path& path) {
        const auto saved = bim_engines::SaveBuilding(*building_, path);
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
                                                   {"bim.stair", &BuildingForms::AskStair}, {"bim.duct", &BuildingForms::AskDuct}};
    auto building = *building_;
    auto forms = Forms();
    std::string id;
    bool isAdded = false;
    if (command == "bim.level") {
        isAdded = forms.AskLevel(building, id);
    } else if (building.Levels().empty()) {
        workspace_.Refuse(tr("Add a level first."));
    } else if (command == "bim.opening") {
        if (std::none_of(building.Elements().begin(), building.Elements().end(), [](const auto& each) { return each.type == bim::IfcElementType::Wall && bim::IsPlainBox(each); })) {
            workspace_.Refuse(tr("Add a wall along X or Y first. Other walls can't take a door or a window yet."));
            return;
        }
        id = selected_;
        isAdded = forms.AskOpening(building, id);
    } else if (const auto part = kParts.find(command); part != kParts.end()) {
        isAdded = (forms.*part->second)(building, LevelInUse(), id);
    }
    if (isAdded) {
        const auto level = building.FindLevel(id);
        const auto part = building.FindElement(id);
        if (Store(building, tr("Added %1.").arg(QString::fromStdString(level ? level->name : part ? part->name : std::string())))) {
            Select(id);
        }
    }
}

void BuildingController::Edit() {
    auto building = *building_;
    auto forms = Forms();
    std::string id = selected_;
    if (id.empty()) {
        workspace_.Refuse(tr("Click a part of the building first."));
    } else if (building.FindLevel(id) ? forms.AskLevel(building, id) : forms.AskEdit(building, id)) {
        Store(building, tr("Changed the building."));
    }
}

void BuildingController::Copy() {
    auto building = *building_;
    std::string id = selected_;
    if (!building.FindElement(id)) {
        workspace_.Refuse(tr("Click a part of the building first."));
    } else if (Forms().AskCopy(building, id) && Store(building, tr("Copied the part."))) {
        Select(id);
    }
}

void BuildingController::Delete() {
    auto building = *building_;
    if (const auto level = building.FindLevel(selected_)) {
        const auto parts = std::count_if(building.Elements().begin(), building.Elements().end(), [&](const auto& each) { return each.levelGlobalId == selected_; });
        if (parts > 0) {
            workspace_.Refuse(tr("%1 still has %2 parts. Delete them first, or move them to another level.").arg(QString::fromStdString(level->name)).arg(parts));
            return;
        }
        building.RemoveLevel(selected_);
    } else if (!building.RemoveElement(selected_)) {
        workspace_.Refuse(tr("Click a part of the building first."));
        return;
    }
    Store(building, tr("Deleted it. Undo brings it back."));
}

void BuildingController::ShowWhat() {
    ParameterDialog panel(tr("Show"), ParameterDialog::HostOr(&workspace_));
    auto* levels = panel.AddList(QStringLiteral("levels"), tr("Levels:"), false);
    for (const auto& level : building_->Levels()) {
        auto* item = new QListWidgetItem(QString::fromStdString(level.name), levels);
        item->setCheckState(hiddenLevels_.contains(level.globalId) ? Qt::Unchecked : Qt::Checked);
    }
    auto* trades = panel.AddList(QStringLiteral("trades"), tr("Trades:"), false);
    for (const auto trade : kTrades) {
        auto* item = new QListWidgetItem(NameOf(trade), trades);
        item->setCheckState(hiddenTrades_.contains(trade) ? Qt::Unchecked : Qt::Checked);
    }
    auto* collisions = panel.AddCheck(QStringLiteral("collisions"), tr("Collisions in red"), showsCollisions_);
    if (!panel.Run()) {
        return;
    }
    hiddenLevels_.clear();
    for (int i = 0; i < levels->count(); ++i) {
        if (levels->item(i)->checkState() != Qt::Checked) {
            hiddenLevels_.insert(building_->Levels()[static_cast<std::size_t>(i)].globalId);
        }
    }
    hiddenTrades_.clear();
    for (int i = 0; i < trades->count(); ++i) {
        if (trades->item(i)->checkState() != Qt::Checked) {
            hiddenTrades_.insert(kTrades[static_cast<std::size_t>(i)]);
        }
    }
    showsCollisions_ = collisions->isChecked();
    panel_->Show(&*building_, hiddenLevels_);
    Draw();
}

} // namespace spark3d::ui::desktop
