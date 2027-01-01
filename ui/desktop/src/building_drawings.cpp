// Drawings of a building: the button that makes a whole set of sheets, and the panel for a single view.
#include "building_controller.hpp"

#include "background_work.hpp"
#include "document_address.hpp"
#include "drawing_canvas.hpp"
#include "drawing_file_models.hpp"
#include "drawing_panel.hpp"
#include "parameter_dialog.hpp"
#include "workspace_commands.hpp"
#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim_engines/building_drawing.hpp"
#include "spark3d/document/length_unit.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QFileInfo>
#include <QLineEdit>
#include <QMessageBox>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <optional>
#include <utility>

namespace spark3d::ui::desktop {

using drawing::BuildingView;
using drawing::Drawing;
using drawing::Sheet;
using drawing::View;
using Kind = drawing::BuildingView::Kind;

namespace {

constexpr double kMm = 1000.0;

QString Tr(const char* text) {
    return BuildingForms::Tr(text);
}

/// Where one looks, and the side of the building that one sees
struct Side {
    double direction;
    const char* name;
    const char* title;
};
constexpr std::array kSides{Side{90.0, "North, at the south side", "South Elevation"}, Side{180.0, "West, at the east side", "East Elevation"},
                            Side{270.0, "South, at the north side", "North Elevation"}, Side{0.0, "East, at the west side", "West Elevation"}};

int SideOf(double direction) {
    for (std::size_t i = 0; i < kSides.size(); ++i) {
        if (std::abs(std::remainder(kSides[i].direction - direction, 360.0)) < 1e-6) {
            return static_cast<int>(i);
        }
    }
    return static_cast<int>(kSides.size()); // An angle of its own
}

kernel::Vec3 MiddleOf(const bim::IfcDocument& building) {
    if (building.Elements().empty()) {
        return {};
    }
    auto box = building.Elements().front().bounds;
    for (const auto& part : building.Elements()) {
        box.min = {std::min(box.min.x, part.bounds.min.x), std::min(box.min.y, part.bounds.min.y), 0.0};
        box.max = {std::max(box.max.x, part.bounds.max.x), std::max(box.max.y, part.bounds.max.y), 0.0};
    }
    return {std::round((box.min.x + box.max.x) * 0.5 * kMm), std::round((box.min.y + box.max.y) * 0.5 * kMm), 0.0};
}

/// What a view of a building shows
class ViewFields {
public:
    ViewFields(ParameterDialog& panel, const bim::IfcDocument& building, const BuildingView& old) : panel_(panel), old_(old) {
        kind_ = panel.AddChoice(QStringLiteral("viewKind"), Tr("Shows:"), {Tr("Plan"), Tr("Ceiling plan"), Tr("Section"), Tr("Elevation")});
        kind_->setCurrentIndex(static_cast<int>(old.kind));
        level_ = panel.AddChoice(QStringLiteral("viewLevel"), Tr("Level:"), {});
        for (const auto& level : building.Levels()) {
            level_->addItem(QString::fromStdString(level.name), QString::fromStdString(level.globalId));
        }
        level_->setCurrentIndex(std::max(0, level_->findData(QString::fromStdString(old.level))));
        cut_ = panel.AddLength(QStringLiteral("cutHeight"), Tr("Cut above the floor:"), old.cutHeight, 1.0, 1.0e5);
        QStringList sides;
        for (const auto& side : kSides) {
            sides << Tr(side.name);
        }
        side_ = panel.AddChoice(QStringLiteral("viewSide"), Tr("Looks:"), sides << Tr("At an angle"));
        side_->setCurrentIndex(SideOf(old.direction));
        angle_ = panel.AddAngle(QStringLiteral("viewAngle"), Tr("Angle from X:"), old.direction, -360.0, 360.0);
        x_ = panel.AddLength(QStringLiteral("cutX"), Tr("Cut at X:"), old.at.x, -1.0e8, 1.0e8);
        y_ = panel.AddLength(QStringLiteral("cutY"), Tr("Cut at Y:"), old.at.y, -1.0e8, 1.0e8);
        depth_ = panel.AddLength(QStringLiteral("viewDepth"), Tr("Shows up to, 0 for all:"), old.depth, 0.0, 1.0e8);
        rooms_ = panel.AddCheck(QStringLiteral("viewRooms"), Tr("Names and areas of rooms"), old.rooms);
        marks_ = panel.AddCheck(QStringLiteral("viewMarks"), Tr("Marks of doors and windows"), old.marks);
        axes_ = panel.AddCheck(QStringLiteral("viewAxes"), Tr("Axes and levels"), old.axes);
        hatch_ = panel.AddCheck(QStringLiteral("viewHatch"), Tr("Hatching of what is cut"), old.hatch);
        site_ = panel.AddCheck(QStringLiteral("viewSite"), Tr("Ground and property line"), old.site);
        phase_ = panel.AddChoice(QStringLiteral("viewPhase"), Tr("Phase:"), {Tr("When finished"), Tr("As it was"), Tr("As it was, with what is torn down"), Tr("All parts")});
        phase_->setCurrentIndex(static_cast<int>(old.phase));
        Show();
    }

    void Show() {
        const bool isPlan = kind_->currentIndex() <= static_cast<int>(Kind::Ceiling);
        const bool isSection = kind_->currentIndex() == static_cast<int>(Kind::Section);
        const double direction = Direction() * std::numbers::pi / 180.0;
        constexpr double kAlong = 1e-6;
        panel_.SetShown(level_, isPlan);
        panel_.SetShown(cut_, kind_->currentIndex() == 0);
        panel_.SetShown(side_, !isPlan);
        panel_.SetShown(angle_, !isPlan && side_->currentIndex() == static_cast<int>(kSides.size()));
        panel_.SetShown(x_, isSection && std::abs(std::cos(direction)) > kAlong);
        panel_.SetShown(y_, isSection && std::abs(std::sin(direction)) > kAlong);
        panel_.SetShown(depth_, isSection);
        panel_.SetShown(rooms_, isPlan);
        panel_.SetShown(hatch_, kind_->currentIndex() != static_cast<int>(Kind::Elevation));
    }

    [[nodiscard]] BuildingView Get() const {
        BuildingView view = old_;
        view.kind = static_cast<Kind>(kind_->currentIndex());
        view.level = level_->currentData().toString().toStdString();
        view.cutHeight = cut_->value();
        view.direction = Direction();
        view.at = {x_->value(), y_->value(), 0.0};
        view.depth = depth_->value();
        view.rooms = rooms_->isChecked();
        view.marks = marks_->isChecked();
        view.axes = axes_->isChecked();
        view.hatch = hatch_->isChecked();
        view.site = site_->isChecked();
        view.phase = static_cast<BuildingView::Phase>(phase_->currentIndex());
        return view;
    }

    /// Such as "LEVEL 1 PLAN"
    [[nodiscard]] QString Title() const {
        switch (static_cast<Kind>(kind_->currentIndex())) {
        case Kind::Plan:
            return Tr("%1 Plan").arg(level_->currentText()).toUpper();
        case Kind::Ceiling:
            return Tr("%1 Ceiling").arg(level_->currentText()).toUpper();
        case Kind::Section:
            return Tr("Section").toUpper();
        default:
            break;
        }
        const auto side = static_cast<std::size_t>(std::max(0, side_->currentIndex()));
        return (side < kSides.size() ? Tr(kSides[side].title) : Tr("Elevation")).toUpper();
    }

private:
    [[nodiscard]] double Direction() const {
        const auto side = static_cast<std::size_t>(std::max(0, side_->currentIndex()));
        return side < kSides.size() ? kSides[side].direction : angle_->value();
    }

    ParameterDialog& panel_;
    BuildingView old_;
    QComboBox* kind_ = nullptr;
    QComboBox* level_ = nullptr;
    ValueBox* cut_ = nullptr;
    QComboBox* side_ = nullptr;
    ValueBox* angle_ = nullptr;
    ValueBox* x_ = nullptr;
    ValueBox* y_ = nullptr;
    ValueBox* depth_ = nullptr;
    QCheckBox* rooms_ = nullptr;
    QCheckBox* marks_ = nullptr;
    QCheckBox* axes_ = nullptr;
    QCheckBox* hatch_ = nullptr;
    QCheckBox* site_ = nullptr;
    QComboBox* phase_ = nullptr;
};

/// Asks for the paper and what the drawing shows. Nothing when the user cancels.
std::optional<bim_engines::BuildingSheets> AskSheets(DesktopWorkspace& workspace, bool imperial, const QString& problem, bim_engines::BuildingSheets wish) {
    ParameterDialog panel(Tr("Building Drawing"), ParameterDialog::HostOr(&workspace));
    QStringList papers;
    int current = 0;
    for (const auto& size : drawing::kSheetSizes) {
        if (std::abs(size.width - wish.width) < 0.1 && std::abs(size.height - wish.height) < 0.1) {
            current = static_cast<int>(papers.size());
        }
        papers << QString::fromLatin1(size.name);
    }
    auto* paper = panel.AddChoice(QStringLiteral("paper"), Tr("Paper:"), papers);
    paper->setCurrentIndex(current);
    QStringList scales{Tr("Automatic")};
    const auto& usual = bim_engines::BuildingScales(imperial);
    for (const double scale : usual) {
        scales << (imperial ? Tr("%1″ = 1′").arg(scale * 12.0) : QString::fromStdString(drawing::ScaleText(scale)));
    }
    auto* scale = panel.AddChoice(QStringLiteral("sheetScale"), Tr("Scale:"), scales);
    const auto now = std::find(usual.begin(), usual.end(), wish.scale);
    scale->setCurrentIndex(now == usual.end() ? 0 : static_cast<int>(now - usual.begin()) + 1);
    auto* plans = panel.AddCheck(QStringLiteral("plans"), Tr("A plan of each level"), wish.plans);
    auto* ceilings = panel.AddCheck(QStringLiteral("ceilings"), Tr("A ceiling plan of each level"), wish.ceilings);
    auto* elevations = panel.AddCheck(QStringLiteral("elevations"), Tr("The four sides"), wish.elevations);
    auto* sections = panel.AddCheck(QStringLiteral("sections"), Tr("Two sections"), wish.sections);
    auto* sizes = panel.AddCheck(QStringLiteral("dimensions"), Tr("Dimensions"), wish.dimensions);
    panel.SetHint(Tr("The drawing follows the building: its views and dimensions change with the walls."));
    panel.SetMessage(problem);
    panel.SetCheck([=]() {
        const bool isAny = plans->isChecked() || ceilings->isChecked() || elevations->isChecked() || sections->isChecked();
        return isAny ? QString() : Tr("Choose at least one kind of view.");
    });
    if (!panel.Run()) {
        return std::nullopt;
    }
    const auto& size = drawing::kSheetSizes.at(static_cast<std::size_t>(std::max(0, paper->currentIndex())));
    wish.width = size.width;
    wish.height = size.height;
    wish.scale = scale->currentIndex() <= 0 ? 0.0 : usual.at(static_cast<std::size_t>(scale->currentIndex() - 1));
    wish.plans = plans->isChecked();
    wish.ceilings = ceilings->isChecked();
    wish.elevations = elevations->isChecked();
    wish.sections = sections->isChecked();
    wish.dimensions = sizes->isChecked();
    wish.imperial = imperial;
    return wish;
}

} // namespace

void BuildingController::MakeDrawing() {
    if (record_.Building()->Elements().empty()) {
        workspace_.Refuse(tr("The building has no parts yet."));
        return;
    }
    const auto unit = workspace_.Unit();
    const bool imperial = unit == document::LengthUnit::Inch;
    if (!workspace_.byTouch_ && !workspace_.HasFileToDraw()) {
        return;
    }
    bim_engines::BuildingSheets wish;
    if (imperial) {
        const auto sheet = std::find_if(drawing::kSheetSizes.begin(), drawing::kSheetSizes.end(), [](const auto& size) { return std::string_view(size.name) == "ANSI D"; });
        wish.width = sheet == drawing::kSheetSizes.end() ? wish.width : sheet->width;
        wish.height = sheet == drawing::kSheetSizes.end() ? wish.height : sheet->height;
    }
    kernel::Result<Drawing> made = kernel::Result<Drawing>::Failure({});
    while (!made) {
        const auto asked = AskSheets(workspace_, imperial, QString::fromStdString(made.error), wish);
        if (!asked) {
            return;
        }
        wish = *asked;
        const auto building = *record_.Building();
        if (!RunInBackground(&workspace_, tr("Building Drawing"), tr("Drawing the building…"), QStringLiteral("buildingProgress"),
                             [&](const std::atomic<bool>&) { made = bim_engines::DrawingOf(building, wish); })) {
            return;
        }
    }
    ShowDrawing(std::move(made.value));
}

void BuildingController::ShowDrawing(Drawing made) {
    if (workspace_.byTouch_) { // A tablet has no tabs, so its drawings stay with their model.
        if (!workspace_.commands_->sheets.IsDrawingUntouched() &&
            QMessageBox::question(ParameterDialog::HostOr(&workspace_), tr("Building Drawing"),
                                  tr("This takes the place of the drawing in this document. Undo brings it back.")) != QMessageBox::Yes) {
            return;
        }
        workspace_.drawing_.Change(tr("Building Drawing").toStdString(), [&](Drawing& drawing) { drawing = std::move(made); });
        workspace_.drawingStarted_ = true;
        emit workspace_.DocumentMutated();
        workspace_.OpenDrawing();
        return;
    }
    const std::string model = CoreName(workspace_.documentPath_);
    const auto unit = workspace_.Unit();
    made.sources = {{0, model}};
    if (!workspace_.StartNewDocument(workspace_.documentName_ + QLatin1Char(' ') + DesktopWorkspace::tr("Drawing%1"))) {
        return;
    }
    if (unit != workspace_.Unit()) {
        auto state = workspace_.session_.ExportState();
        document::SetUnit(state, unit);
        static_cast<void>(workspace_.session_.LoadState(state));
    }
    workspace_.StartDrawingFile(made, QString::fromStdString(model));
    workspace_.isRecovered_ = true; // There is something to save.
    workspace_.UpdateDocumentTitle();
    emit workspace_.StatusMessage(tr("Double-click a view to change it. The Building button of the Drawing tab adds more views."));
}

std::optional<std::pair<int, bim::IfcDocument>> BuildingController::DrawnBuilding(std::optional<int> source) {
    std::string text;
    int found = source.value_or(0);
    if (!workspace_.drawingFile_) {
        text = workspace_.session_.Record(bim::kBuildingRecord);
    } else if (!source) {
        auto files = workspace_.FilesToDraw();
        if (files.empty()) {
            files.push_back(workspace_.AskWhatToDraw());
        }
        for (const auto& file : files) {
            const auto id = file.isEmpty() ? std::nullopt : workspace_.DrawnIdOf(file);
            if (id && !workspace_.drawingFile_->models.at(*id).building.empty()) {
                found = *id;
                text = workspace_.drawingFile_->models.at(*id).building;
                break;
            }
        }
        if (std::all_of(files.begin(), files.end(), [](const QString& file) { return file.isEmpty(); })) {
            return std::nullopt; // Cancelled
        }
    } else if (const auto drawn = workspace_.drawingFile_->models.find(found); drawn != workspace_.drawingFile_->models.end()) {
        text = drawn->second.building;
    }
    auto building = bim::IfcDocument::ParseIfc4(text);
    if (text.empty() || !building || building.value.Levels().empty()) {
        workspace_.Refuse(tr("There is no building in this model. The Building tab makes one."));
        return std::nullopt;
    }
    return std::pair(found, std::move(building.value));
}

void BuildingController::AddDrawnView() {
    workspace_.GoToSheet();
    auto& canvas = *workspace_.drawingCanvas_;
    canvas.SetTool(DrawingCanvas::Tool::Select);
    const auto drawn = DrawnBuilding(std::nullopt);
    if (!drawn) {
        return;
    }
    const auto& building = drawn->second;
    BuildingView start;
    start.level = building.Levels().front().globalId;
    start.at = MiddleOf(building);
    ParameterDialog panel(tr("Building View"), &workspace_);
    ViewFields fields(panel, building, start);
    auto* scale = AddScale(panel, {});
    const auto* other = [&]() -> const View* {
        for (const auto& view : canvas.CurrentSheet().views) {
            if (view.building) {
                return &view;
            }
        }
        return nullptr;
    }();
    constexpr double kUsual = 0.01; // 1:100
    scale->setCurrentText(QString::fromStdString(drawing::ScaleText(other ? other->scale : kUsual)));
    auto* sizes = panel.AddCheck(QStringLiteral("dimensions"), tr("Dimensions"), true);
    int added = 0;
    const auto change = [&](Drawing& drawing, Sheet& sheet) {
        if (workspace_.drawingFile_ && !drawing::FindSource(drawing, drawn->first)) {
            drawing.sources.push_back({drawn->first, workspace_.drawingFile_->models.at(drawn->first).file.toStdString()});
        }
        View view;
        view.source = drawn->first;
        view.building = fields.Get();
        view.frame = drawing::FrameOf(*view.building);
        view.scale = ScaleOf(scale).value_or(kUsual);
        view.centerMarks = false;
        view.showLabel = true;
        view.name = fields.Title().toStdString();
        const auto& model = canvas.CurrentModel();
        const auto taken = drawing::TakenAreas(drawing, static_cast<std::size_t>(canvas.SheetIndex()), model, canvas.Info());
        added = drawing::PlaceView(drawing, sheet, model, view, drawing::FreeCenter(sheet, model, view, taken));
        if (sizes->isChecked() && view.building->kind == Kind::Plan) {
            const View placed = *drawing::FindView(sheet, added);
            const auto geometry = model.Geometry(sheet, placed);
            if (!geometry->pending) {
                bim_engines::AddPlanDimensions(drawing, sheet, placed, *geometry, building);
            }
        }
    };
    panel.SetCheck([&]() { return ScaleOf(scale) ? QString() : ScaleHelp(); });
    connect(&canvas, &DrawingCanvas::ViewFinished, &panel, [&panel]() { emit panel.ValueChanged(); });
    const bool isAdded = workspace_.RunDrawingPanel(panel, tr("Building View"), change, [&]() {
        fields.Show();
        panel.SetShown(sizes, fields.Get().kind == Kind::Plan);
        panel.SetMessage(ScaleOf(scale) ? QString() : ScaleHelp());
    });
    if (isAdded) {
        canvas.SelectItem(added);
    }
}

void BuildingController::EditDrawnView(int id) {
    auto& canvas = *workspace_.drawingCanvas_;
    const View old = *drawing::FindView(canvas.CurrentSheet(), id);
    const auto drawn = DrawnBuilding(drawing::SourceOf(canvas.CurrentSheet(), old));
    if (!drawn || !old.building) {
        return;
    }
    ParameterDialog panel(tr("Edit View"), &workspace_);
    ViewFields fields(panel, drawn->second, *old.building);
    auto* scale = AddScale(panel, {});
    scale->setCurrentText(QString::fromStdString(drawing::ScaleText(old.scale)));
    auto* name = panel.AddText(QStringLiteral("name"), tr("Name of the view:"), QString::fromStdString(old.name));
    auto* label = panel.AddCheck(QStringLiteral("label"), tr("Name on the sheet"), old.showLabel);
    const auto change = [&](Drawing&, Sheet& sheet) {
        auto& view = *drawing::FindView(sheet, id);
        view.building = fields.Get();
        view.frame = drawing::FrameOf(*view.building);
        view.scale = ScaleOf(scale).value_or(old.scale);
        view.name = name->text().trimmed().toStdString();
        view.showLabel = label->isChecked() && !view.name.empty();
    };
    panel.SetCheck([&]() { return ScaleOf(scale) ? QString() : ScaleHelp(); });
    static_cast<void>(workspace_.RunDrawingPanel(panel, tr("Edit View"), change, [&]() {
        fields.Show();
        panel.SetMessage(ScaleOf(scale) ? QString() : ScaleHelp());
    }));
}

} // namespace spark3d::ui::desktop
