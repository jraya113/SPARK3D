#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "building_controller.hpp"
#include "drawing_canvas.hpp"
#include "parameter_dialog.hpp"
#include "ribbon_builder.hpp"
#include "workspace_commands.hpp"

#include <QTabWidget>
#include <QToolButton>
#include <QTreeWidget>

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
        {QStringLiteral("holeTableButton"), Tool::HoleTable},
        {QStringLiteral("baselineDimensionButton"), Tool::Baseline},
        {QStringLiteral("chainDimensionButton"), Tool::Chain},
        {QStringLiteral("ordinateDimensionButton"), Tool::Ordinate},
        {QStringLiteral("centerMarkButton"), Tool::CenterMark},
        {QStringLiteral("centerLineButton"), Tool::CenterLine},
        {QStringLiteral("holeCircleButton"), Tool::HoleCircle},
        {QStringLiteral("sheetLineButton"), Tool::SheetLine},
        {QStringLiteral("sheetRectangleButton"), Tool::SheetRectangle},
        {QStringLiteral("sheetCircleButton"), Tool::SheetCircle},
        {QStringLiteral("sheetArcButton"), Tool::SheetArc},
        {QStringLiteral("revisionCloudButton"), Tool::Cloud},
        {QStringLiteral("revisionMarkButton"), Tool::RevisionTag},
        {QStringLiteral("breakOutButton"), Tool::BreakOut},
        {QStringLiteral("sliceViewButton"), Tool::Slice},
        {QStringLiteral("cropViewButton"), Tool::Crop},
        {QStringLiteral("holeNoteButton"), Tool::HoleNote},
        {QStringLiteral("chamferNoteButton"), Tool::ChamferNote},
        {QStringLiteral("bendNoteButton"), Tool::BendNote},
        {QStringLiteral("punchNoteButton"), Tool::PunchNote},
        {QStringLiteral("overlayViewButton"), Tool::Overlay},
        {QStringLiteral("magneticLineButton"), Tool::Magnet}};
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
                                               tr("Puts a view of the model on the sheet, and more views beside it with a click"),
                                               [this]() { commands_->views.OnBaseView(); }));
    auto* projected = MakeLargeButton(this, tool("projectedViewButton", tr("Projected\nView"), "projected-view",
                                                 tr("Makes a view from another side of an existing one")));
    auto* moreViews = MakeSmallButtons(
        this, {tool("auxiliaryViewButton", tr("Auxiliary"), "auxiliary-view", tr("Looks squarely at a slanted edge")),
               tool("drawingSectionButton", tr("Section"), "drawing-section", tr("Cuts a view along a line and shows the inside")),
               tool("detailViewButton", tr("Detail"), "detail-view", tr("Enlarges a round part of a view"))});
    auto* otherViews = MakeSmallButtons(
        this, {tool("overlayViewButton", tr("Overlay"), "overlay-view", tr("Shows moving parts in another position too, in thin lines")),
               command("draftViewButton", tr("Draft"), "draft-view", tr("Makes an empty view with its own scale, to draw in"), [this]() { commands_->views.OnDraftView(); }),
               command("buildingViewButton", tr("Building"), "building-view", tr("Puts a plan, a section or an elevation of a building on the sheet"),
                       [this]() { BuildingController::Of(*this)->AddDrawnView(); }),
               command("autoDrawingButton", tr("Automatic"), "auto-drawing", tr("Fills a sheet by itself: views, sizes, notes at holes and, for an assembly, the parts list"),
                       [this]() { OnAutoDrawing(); })});
    auto* changes = MakeSmallButtons(
        this, {tool("breakViewButton", tr("Break"), "break-view", tr("Leaves out the middle of a long part")),
               tool("breakOutButton", tr("Break Out"), "break-out-view", tr("Takes a piece of the part away and shows the inside there")),
               tool("sliceViewButton", tr("Slice"), "slice-view", tr("Shows only the cut faces along lines that you draw in another view"))});
    auto* moreChanges = MakeSmallButtons(
        this, {tool("cropViewButton", tr("Crop"), "crop-view", tr("Leaves out what is outside a frame")),
               command("flatViewButton", tr("Flat Pattern"), "flat-pattern-view", tr("Shows a sheet metal part unfolded, with its bends"),
                       [this]() { commands_->views.OnFlatView(); })});
    auto* dimension = MakeLargeButton(this, tool("drawingDimensionButton", tr("Dimension"), "drawing-dimension",
                                                 tr("Writes the size of an edge, a circle, a distance or an angle on the sheet")));
    auto* dimensionSets = MakeSmallButtons(
        this, {tool("baselineDimensionButton", tr("Baseline"), "baseline-dimension", tr("Measures several places from the same edge")),
               tool("chainDimensionButton", tr("Chain"), "chain-dimension", tr("Measures from one place to the next, on one line")),
               tool("ordinateDimensionButton", tr("Ordinate"), "ordinate-dimension", tr("Writes only how far each place is from the first one"))});
    auto* quickDimensions = MakeSmallButtons(
        this, {command("autoDimensionButton", tr("Automatic"), "auto-dimension", tr("Adds the dimensions that a simple part needs"),
                       [this]() { commands_->items.OnAutoDimension(); }),
               command("arrangeDimensionsButton", tr("Arrange"), "arrange-dimensions", tr("Puts the dimensions at even distances around the views"),
                       [this]() { commands_->items.OnArrangeDimensions(); }),
               command("retrieveDimensionsButton", tr("Retrieve"), "retrieve-dimensions",
                       tr("Brings the sizes of sketches and features onto the sheet. Changing one there changes the part"),
                       [this]() { commands_->items.OnRetrieveDimensions(); })});
    auto* centers = MakeSmallButtons(
        this, {tool("centerMarkButton", tr("Center Mark"), "center-mark", tr("Puts a cross on a circle")),
               tool("centerLineButton", tr("Center Line"), "center-line", tr("Draws the line midway between two edges or through two holes")),
               tool("holeCircleButton", tr("Hole Circle"), "hole-circle", tr("Draws the circle on which several holes lie"))});
    auto* autoCenters = MakeSmallButtons(
        this, {command("autoCentersButton", tr("Automatic"), "auto-centers", tr("Chooses which center marks and center lines the views draw by themselves"),
                       [this]() { commands_->views.OnAutoCenters(); })});
    auto* featureNotes = MakeSmallButtons(
        this, {tool("holeNoteButton", tr("Hole and Thread"), "hole-note", tr("Writes the size, depth and thread of a hole, and how many there are")),
               tool("chamferNoteButton", tr("Chamfer"), "chamfer-note", tr("Writes the length and the angle of a chamfer"))});
    auto* sheetNotes = MakeSmallButtons(
        this, {tool("bendNoteButton", tr("Bend"), "bend-note", tr("Writes the direction, angle and radius of a bend in a flat pattern")),
               tool("punchNoteButton", tr("Punch"), "punch-note", tr("Writes the size of a punched shape in a flat pattern, and how many there are"))});
    auto* text = MakeLargeButton(this, tool("drawingTextButton", tr("Text"), "drawing-text", tr("Writes a note on the sheet")));
    auto* leader = MakeLargeButton(this, tool("leaderTextButton", tr("Leader\nText"), "leader-text", tr("Writes a note with an arrow to the model")));
    auto* symbols = MakeSmallButtons(
        this, {tool("surfaceTextureButton", tr("Surface"), "surface-texture", tr("Says how smooth a face has to be")),
               tool("geometricToleranceButton", tr("Tolerance"), "geometric-tolerance", tr("Limits the form or the place of a face or a hole")),
               tool("datumButton", tr("Datum"), "datum", tr("Names a face that tolerances refer to"))});
    auto* moreSymbols = MakeSmallButtons(
        this, {tool("weldSymbolButton", tr("Weld"), "weld-symbol", tr("Says how two parts are welded together")),
               command("ownSymbolButton", tr("My Symbols"), "own-symbol", tr("Puts a symbol on the sheet that you drew yourself, or took from a DXF file"),
                       [this]() { commands_->symbols.OnOwnSymbol(); })});
    auto* balloon = MakeLargeButton(this, tool("balloonButton", tr("Balloon"), "balloon", tr("Shows the number of a part in the parts list")));
    auto* balloons = MakeSmallButtons(
        this, {command("autoBalloonButton", tr("Auto Balloon"), "auto-balloon", tr("Gives every visible part a balloon"), [this]() { commands_->items.OnAutoBalloon(); }),
               command("alignBalloonsButton", tr("Align Balloons"), "align-balloons", tr("Puts the balloons in a line, and numbers the parts in their order"),
                       [this]() { commands_->items.OnAlignBalloons(); }),
               tool("magneticLineButton", tr("Magnetic Line"), "magnetic-line", tr("Draws a line that notes, balloons and symbols stick to. It is not printed"))});
    auto* lines = MakeSmallButtons(
        this, {tool("sheetLineButton", tr("Line"), "sheet-line", tr("Draws lines on the sheet")),
               tool("sheetRectangleButton", tr("Rectangle"), "sheet-rectangle", tr("Draws a rectangle on the sheet")),
               tool("sheetCircleButton", tr("Circle"), "sheet-circle", tr("Draws a circle on the sheet"))});
    auto* moreLines = MakeSmallButtons(
        this, {tool("sheetArcButton", tr("Arc"), "sheet-arc", tr("Draws an arc on the sheet through three points")),
               command("insertPictureButton", tr("Picture"), "sheet-picture", tr("Puts a picture from a file on the sheet"), [this]() { commands_->items.OnInsertSheetPicture(); })});
    auto* tables = MakeSmallButtons(
        this, {command("partsListButton", tr("Parts List"), "parts-list", tr("Lists the parts of the model on the sheet"), [this]() { commands_->tables.OnPartsList(); }),
               tool("holeTableButton", tr("Hole Table"), "hole-table", tr("Lists the places and sizes of the holes in a view")),
               command("bendTableButton", tr("Bend Table"), "bend-table", tr("Lists the bends of a flat pattern"), [this]() { commands_->tables.OnBendTable(); })});
    auto* revisions = MakeSmallButtons(
        this, {command("revisionTableButton", tr("Revisions"), "revision-table", tr("Lists what changed in the drawing, and when"),
                       [this]() { commands_->tables.OnRevisionTable(); }),
               tool("revisionCloudButton", tr("Cloud"), "revision-cloud", tr("Draws a cloud around what has changed")),
               tool("revisionMarkButton", tr("Mark"), "revision-mark", tr("Puts the letter of the revision in a triangle beside a change"))});
    auto* moreTables = MakeSmallButtons(
        this, {command("weldTableButton", tr("Weld Table"), "weld-table", tr("Lists the welds of the model with their length and weight"),
                       [this]() { commands_->tables.OnWeldTable(); }),
               command("harnessSheetButton", tr("Harness"), "harness-drawing", tr("Lays a cable flat on the sheet, with its wires, connectors and lengths"),
                       [this]() { commands_->tables.OnHarnessSheet(); }),
               command("customTableButton", tr("Custom Table"), "custom-table", tr("Puts a table on the sheet that you fill in yourself"),
                       [this]() { commands_->tables.EditCustomTable(0); })});
    auto* lastTables = MakeSmallButtons(
        this, {command("versionsTableButton", tr("Sizes"), "versions-table", tr("Lists the sizes that the part comes in, from its table of configurations"),
                       [this]() { commands_->tables.OnVersionsTable(); }),
               command("cutTableButton", tr("Cut List"), "cut-list", tr("Lists the lengths and end angles of the frames, pipes and wires of the model"),
                       [this]() { commands_->tables.OnCutTable(); })});
    auto* looks = MakeSmallButtons(
        this, {command("drawingStylesButton", tr("Styles"), "drawing-styles", tr("Sets the font, arrows and distances of dimensions and texts"),
                       [this]() { commands_->styles.OnDrawingStyles(); }),
               command("drawingLayersButton", tr("Layers"), "drawing-layers", tr("Sets the color, width and type of lines, and hides some of them"),
                       [this]() { commands_->styles.OnDrawingLayers(); })});
    auto* newSheet = MakeLargeButton(this, command("newSheetButton", tr("New\nSheet"), "new-sheet", tr("Adds an empty sheet to the drawing"),
                                                   [this]() { commands_->sheets.OnNewSheet(); }));
    auto* sheets = MakeSmallButtons(
        this, {command("sheetSetupButton", tr("Sheet Setup"), "sheet-setup",
                       tr("Sets the paper size, the projection and the title block"), [this]() { commands_->sheets.OnSheetSetup(); })});
    auto* templates = MakeSmallButtons(
        this, {command("openTemplateButton", tr("Open Template"), "open-template", tr("Gives the sheet the paper, the title block and the notes of a template"),
                       [this]() { commands_->sheets.OnOpenTemplate(); }),
               command("saveTemplateButton", tr("Save Template"), "save-template", tr("Keeps this sheet without its views, for other drawings"),
                       [this]() { commands_->sheets.OnSaveTemplate(); }),
               command("titleBlockButton", tr("Title Block"), "title-block", tr("Puts your own title block on the sheets, from a DXF file"),
                       [this]() { commands_->sheets.OnTitleBlock(); })});
    auto* pdf = MakeLargeButton(this, command("exportDrawingButton", tr("Export\nPDF"), "export-pdf",
                                              tr("Writes all sheets to a PDF file"), [this]() { OnExportDrawing(DrawingFormat::Pdf); }));
    auto* dxf = MakeLargeButton(this, command("exportDrawingDxfButton", tr("Export\nDXF"), "export-drawing-dxf",
                                              tr("Writes this sheet to a DXF file for other CAD programs"),
                                              [this]() { OnExportDrawing(DrawingFormat::Dxf); }));
    auto* dwg = MakeLargeButton(this, command("exportDrawingDwgButton", tr("Export\nDWG"), "export-drawing-dwg",
                                              tr("Writes this sheet to a DWG file for AutoCAD and similar programs"),
                                              [this]() { OnExportDrawing(DrawingFormat::Dwg); }));
    auto* print = MakeLargeButton(this, command("printDrawingsButton", tr("Print\nDrawings"), "print-drawings",
                                                tr("Prints the drawings of several documents at once"), [this]() { OnPrintDrawings(); }));
    // Two tabs, as in Inventor. The second one is there while the sheet is shown.
    drawingTabIndex_ = ribbon_->addTab(MakeRibbonTab(ribbon_, {{tr("Create"), {base, projected, moreViews, otherViews}, true},
                                                               {tr("Modify"), {changes, moreChanges}, true},
                                                               {tr("Sketch"), {lines, moreLines}},
                                                               {tr("Sheets"), {newSheet, sheets, templates}},
                                                               {tr("Export"), {pdf, dxf, dwg, print}}}),
                                       tr("Drawing"));
    sheetAnnotateTabIndex_ = ribbon_->addTab(MakeRibbonTab(ribbon_, {{tr("Dimension"), {dimension, dimensionSets, quickDimensions}, true},
                                                                     {tr("Feature Notes"), {featureNotes, sheetNotes}, true},
                                                                     {tr("Text"), {text, leader}, true},
                                                                     {tr("Symbols"), {symbols, moreSymbols, centers, autoCenters}},
                                                                     {tr("Table"), {tables, moreTables, lastTables}},
                                                                     {tr("Balloon"), {balloon, balloons}},
                                                                     {tr("Revision"), {revisions}},
                                                                     {tr("Format"), {looks}}}),
                                             tr("Annotate"));
    ribbon_->setTabVisible(sheetAnnotateTabIndex_, false);
    for (const int tab : {drawingTabIndex_, sheetAnnotateTabIndex_}) {
        for (auto* button : ribbon_->widget(tab)->findChildren<QToolButton*>()) {
            if (ToolButtons().contains(button->objectName())) {
                button->setCheckable(true);
                drawingButtons_.push_back(button);
            }
        }
    }
}

void DesktopWorkspace::GoToSheet() {
    if (!IsSheetTab(ribbon_->currentIndex())) {
        ribbon_->setCurrentIndex(drawingTabIndex_);
    }
    ShowDrawing(true);
}

QString DesktopWorkspace::TabName(int index) const {
    return index == drawingTabIndex_ || index == sheetAnnotateTabIndex_ ? tr("Drawing") : ribbon_->tabText(index);
}

void DesktopWorkspace::ShowDrawingTabs() {
    ribbon_->setTabText(drawingTabIndex_, drawingShown_ ? tr("Place Views") : tr("Drawing"));
    ShowUsableTabs();
    modelBrowser_->setVisible(!drawingShown_);
    drawingBrowser_->setVisible(drawingShown_);
}

void DesktopWorkspace::StartDrawingTool(const QString& button) {
    GoToSheet();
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
