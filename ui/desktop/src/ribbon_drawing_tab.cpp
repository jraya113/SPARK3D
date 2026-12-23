#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "drawing_canvas.hpp"
#include "parameter_dialog.hpp"
#include "ribbon_builder.hpp"

#include <QTabWidget>
#include <QToolButton>

#include <map>

namespace spark3d::ui::desktop {

namespace {

using Tool = DrawingCanvas::Tool;

const std::map<QString, Tool>& ToolButtons() {
    static const std::map<QString, Tool> tools{
        {QStringLiteral("projectedViewButton"), Tool::Projected},
        {QStringLiteral("auxiliaryViewButton"), Tool::Auxiliary},
        {QStringLiteral("drawingSectionButton"), Tool::Section},
        {QStringLiteral("detailViewButton"), Tool::Detail},
        {QStringLiteral("breakViewButton"), Tool::Break},
        {QStringLiteral("drawingDimensionButton"), Tool::Dimension},
        {QStringLiteral("drawingTextButton"), Tool::Text},
        {QStringLiteral("leaderTextButton"), Tool::Leader},
        {QStringLiteral("balloonButton"), Tool::Balloon},
        {QStringLiteral("datumButton"), Tool::Datum},
        {QStringLiteral("surfaceTextureButton"), Tool::SurfaceTexture},
        {QStringLiteral("geometricToleranceButton"), Tool::GeometricTolerance},
        {QStringLiteral("weldSymbolButton"), Tool::Weld},
        {QStringLiteral("holeTableButton"), Tool::HoleTable}};
    return tools;
}

} // namespace

void DesktopWorkspace::BuildDrawingTab() {
    const auto command = [this](const char* name, const QString& text, const char* icon, const QString& tip, auto run) {
        return RibbonItem{QString::fromLatin1(name), text, QString::fromLatin1(icon),
                          [this, run]() { ParameterDialog::RunCommand(this, run); }, tip};
    };
    const auto tool = [this, command](const char* name, const QString& text, const char* icon, const QString& tip) {
        return command(name, text, icon, tip, [this, id = QString::fromLatin1(name)]() { StartDrawingTool(id); });
    };
    auto* base = MakeLargeButton(this, command("baseViewsButton", tr("Base\nView"), "base-views",
                                               tr("Puts the model on the sheet, with other views beside it if you like"),
                                               [this]() { OnBaseView(); }));
    auto* projected = MakeLargeButton(this, tool("projectedViewButton", tr("Projected\nView"), "projected-view",
                                                 tr("Makes a view from another side of an existing one")));
    auto* moreViews = MakeSmallButtons(
        this, {tool("auxiliaryViewButton", tr("Auxiliary"), "auxiliary-view", tr("Looks squarely at a slanted edge")),
               tool("drawingSectionButton", tr("Section"), "drawing-section", tr("Cuts a view along a line and shows the inside")),
               tool("detailViewButton", tr("Detail"), "detail-view", tr("Enlarges a round part of a view"))});
    auto* changes = MakeSmallButtons(
        this, {tool("breakViewButton", tr("Break"), "break-view", tr("Leaves out the middle of a long part"))});
    auto* dimension = MakeLargeButton(this, tool("drawingDimensionButton", tr("Dimension"), "drawing-dimension",
                                                 tr("Writes the size of an edge, a circle, a distance or an angle on the sheet")));
    auto* texts = MakeSmallButtons(
        this, {tool("drawingTextButton", tr("Text"), "drawing-text", tr("Writes a note on the sheet")),
               tool("leaderTextButton", tr("Leader Text"), "leader-text", tr("Writes a note with an arrow to the model"))});
    auto* symbols = MakeSmallButtons(
        this, {tool("surfaceTextureButton", tr("Surface"), "surface-texture", tr("Says how smooth a face has to be")),
               tool("geometricToleranceButton", tr("Tolerance"), "geometric-tolerance", tr("Limits the form or the place of a face or a hole")),
               tool("datumButton", tr("Datum"), "datum", tr("Names a face that tolerances refer to"))});
    auto* moreSymbols = MakeSmallButtons(
        this, {tool("weldSymbolButton", tr("Weld"), "weld-symbol", tr("Says how two parts are welded together")),
               tool("balloonButton", tr("Balloon"), "balloon", tr("Shows the number of a part in the parts list"))});
    auto* tables = MakeSmallButtons(
        this, {command("partsListButton", tr("Parts List"), "parts-list", tr("Lists the parts of the model on the sheet"), [this]() { OnPartsList(); }),
               tool("holeTableButton", tr("Hole Table"), "hole-table", tr("Lists the places and sizes of the holes in a view")),
               command("revisionTableButton", tr("Revisions"), "revision-table", tr("Lists what changed in the drawing, and when"),
                       [this]() { OnRevisionTable(); })});
    auto* moreTables = MakeSmallButtons(
        this, {command("weldTableButton", tr("Weld Table"), "weld-table", tr("Lists the welds of the model with their length and weight"),
                       [this]() { OnWeldTable(); }),
               command("harnessSheetButton", tr("Harness"), "harness-drawing", tr("Lays a cable flat on the sheet, with its wires, connectors and lengths"),
                       [this]() { OnHarnessSheet(); })});
    auto* sheets = MakeSmallButtons(
        this, {command("newSheetButton", tr("New Sheet"), "new-sheet", tr("Adds an empty sheet to the drawing"),
                       [this]() { OnNewSheet(); }),
               command("sheetSetupButton", tr("Sheet Setup"), "sheet-setup",
                       tr("Sets the paper size, the projection and the title block"), [this]() { OnSheetSetup(); })});
    auto* templates = MakeSmallButtons(
        this, {command("openTemplateButton", tr("Open Template"), "open-template", tr("Gives the sheet the paper, the title block and the notes of a template"),
                       [this]() { OnOpenTemplate(); }),
               command("saveTemplateButton", tr("Save Template"), "save-template", tr("Keeps this sheet without its views, for other drawings"),
                       [this]() { OnSaveTemplate(); }),
               command("titleBlockButton", tr("Title Block"), "title-block", tr("Puts your own title block on the sheets, from a DXF file"),
                       [this]() { OnTitleBlock(); })});
    auto* pdf = MakeLargeButton(this, command("exportDrawingButton", tr("Export\nPDF"), "export-pdf",
                                              tr("Writes all sheets to a PDF file"), [this]() { OnExportDrawing(false); }));
    auto* dxf = MakeLargeButton(this, command("exportDrawingDxfButton", tr("Export\nDXF"), "export-drawing-dxf",
                                              tr("Writes this sheet to a DXF file for other CAD programs"),
                                              [this]() { OnExportDrawing(true); }));
    drawingTabIndex_ = ribbon_->addTab(MakeRibbonTab(ribbon_, {{tr("Create"), {base, projected, moreViews, changes}, true},
                                                               {tr("Annotate"), {dimension, texts}, true},
                                                               {tr("Symbols"), {symbols, moreSymbols}},
                                                               {tr("Tables"), {tables, moreTables}},
                                                               {tr("Sheets"), {sheets, templates}},
                                                               {tr("Export"), {pdf, dxf}}}),
                                       tr("Drawing"));
    for (auto* button : ribbon_->widget(drawingTabIndex_)->findChildren<QToolButton*>()) {
        if (ToolButtons().contains(button->objectName())) {
            button->setCheckable(true);
            drawingButtons_.push_back(button);
        }
    }
}

void DesktopWorkspace::StartDrawingTool(const QString& button) {
    ribbon_->setCurrentIndex(drawingTabIndex_);
    ShowDrawing(true);
    const Tool tool = ToolButtons().at(button);
    // A second click on the button ends the tool.
    drawingCanvas_->SetTool(drawingCanvas_->CurrentTool() == tool ? Tool::Select : tool);
}

void DesktopWorkspace::UpdateDrawingButtons() {
    for (auto* button : drawingButtons_) {
        button->setChecked(drawingCanvas_ && drawingShown_ && drawingCanvas_->CurrentTool() == ToolButtons().at(button->objectName()));
    }
}

} // namespace spark3d::ui::desktop
