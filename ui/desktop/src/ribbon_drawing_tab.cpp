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
        {QStringLiteral("projectedViewButton"), Tool::Projected}, {QStringLiteral("auxiliaryViewButton"), Tool::Auxiliary}, {QStringLiteral("drawingSectionButton"), Tool::Section}, {QStringLiteral("detailViewButton"), Tool::Detail}, {QStringLiteral("drawingDimensionButton"), Tool::Dimension}, {QStringLiteral("drawingTextButton"), Tool::Text}, {QStringLiteral("leaderTextButton"), Tool::Leader}};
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
    auto* dimension = MakeLargeButton(this, tool("drawingDimensionButton", tr("Dimension"), "drawing-dimension",
                                                 tr("Writes the size of an edge, a circle, a distance or an angle on the sheet")));
    auto* texts = MakeSmallButtons(
        this, {tool("drawingTextButton", tr("Text"), "drawing-text", tr("Writes a note on the sheet")),
               tool("leaderTextButton", tr("Leader Text"), "leader-text", tr("Writes a note with an arrow to the model"))});
    auto* sheets = MakeSmallButtons(
        this, {command("newSheetButton", tr("New Sheet"), "new-sheet", tr("Adds an empty sheet to the drawing"),
                       [this]() { OnNewSheet(); }),
               command("sheetSetupButton", tr("Sheet Setup"), "sheet-setup",
                       tr("Sets the paper size, the projection and the title block"), [this]() { OnSheetSetup(); })});
    auto* pdf = MakeLargeButton(this, command("exportDrawingButton", tr("Export\nPDF"), "export-pdf",
                                              tr("Writes all sheets to a PDF file"), [this]() { OnExportDrawing(false); }));
    auto* dxf = MakeLargeButton(this, command("exportDrawingDxfButton", tr("Export\nDXF"), "export-drawing-dxf",
                                              tr("Writes this sheet to a DXF file for other CAD programs"),
                                              [this]() { OnExportDrawing(true); }));
    drawingTabIndex_ = ribbon_->addTab(MakeRibbonTab(ribbon_, {{tr("Create"), {base, projected, moreViews}, true},
                                                               {tr("Annotate"), {dimension, texts}},
                                                               {tr("Sheets"), {sheets}},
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
