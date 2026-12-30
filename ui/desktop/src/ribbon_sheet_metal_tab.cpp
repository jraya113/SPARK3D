#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "file_dialogs.hpp"
#include "flat_pattern_tab.hpp"
#include "picked_file.hpp"
#include "ribbon_builder.hpp"
#include "spark3d/document/sheet_metal_body.hpp"
#include "spark3d/sheetmetal/sheetmetal_engine.hpp"
#include "spark3d/viewport/measurement.hpp"

#include <QFileDialog>
#include <QTabWidget>
#include <QToolButton>

namespace spark3d::ui::desktop {

void DesktopWorkspace::BuildSheetMetalTab() {
    const auto large = [this](const RibbonItem& item) -> QWidget* { return MakeLargeButton(this, item); };
    const auto small = [this](const std::vector<RibbonItem>& items) { return MakeSmallButtons(this, items); };
    ribbon_->addTab(
        MakeRibbonTab(
            ribbon_,
            {{tr("Sketch"),
              {large(CommandItem("sheetSketchButton", tr("Start 2D\nSketch"), "sketch.on_face",
                                 tr("Draws on a flat face or on a plane, then comes back to this tab")))}},
             {tr("Create"),
              {large(CommandItem("sheetFaceButton", tr("Face"), "sheet.face", tr("Makes a flat sheet"))),
               large(CommandItem("sheetContourButton", tr("Contour\nFlange"), "sheet.contour",
                                 tr("Makes a bent sheet from the lines of a sketch"))),
               large(CommandItem("sheetFlangeButton", tr("Flange"), "sheet.flange", tr("Bends walls up at edges of a sheet"))),
               large(CommandItem("sheetHemButton", tr("Hem"), "sheet.hem", tr("Folds edges of a sheet back on themselves"))),
               large(CommandItem("sheetConvertButton", tr("Convert"), "sheet.convert",
                                 tr("Turns a solid into a folded sheet"))),
               small({CommandItem("sheetLoftButton", tr("Lofted Flange"), "sheet.loft",
                                  tr("Makes a folded duct between two closed sketches")),
                      CommandItem("sheetRollButton", tr("Contour Roll"), "sheet.roll",
                                  tr("Turns the lines of a sketch around an axis into a sheet")),
                      CommandItem("sheetJoinButton", tr("Bend"), "sheet.join",
                                  tr("Joins two sheets, or two edges of one, with a bend"))})}},
             {tr("Modify"),
              {large(CommandItem("sheetCutButton", tr("Cut"), "sheet.cut",
                                 tr("Cuts a sketch out of a sheet, also across its bends"))),
               small({CommandItem("sheetFoldButton", tr("Fold"), "sheet.fold", tr("Folds a sheet along the line of a sketch")),
                      CommandItem("sheetRipButton", tr("Rip"), "sheet.rip", tr("Cuts a sheet open along a sketch")),
                      CommandItem("sheetCornerButton", tr("Corner"), "sheet.corner",
                                  tr("Lengthens two walls until they meet"))}),
               small({CommandItem("sheetPunchButton", tr("Punch"), "sheet.punch",
                                  tr("Punches holes or dimples at the points of a sketch")),
                      CommandItem("sheetUnfoldButton", tr("Unfold"), "sheet.unfold",
                                  tr("Lays bends flat, so that you can cut across them")),
                      CommandItem("sheetRefoldButton", tr("Refold"), "sheet.refold", tr("Folds unfolded bends again"))})}},
             {tr("Flat Pattern"),
              {small({CommandItem("sheetSideButton", tr("Front Side"), "sheet.side",
                                  tr("Chooses the side that the flat pattern shows")),
                      CommandItem("sheetMarkButton", tr("Forming Line"), "sheet.mark",
                                  tr("Shows the lines of a sketch as center lines in the flat pattern"))}),
               large({QStringLiteral("flatPatternButton"), tr("Flat\nPattern"), QStringLiteral("flat-pattern"),
                      [this]() { OnShowFlatPattern(); }, tr("Unfolds the part in the 3D view and lists its bends")}),
               large({QStringLiteral("flatPatternDxfButton"), tr("Export\nDXF"), QStringLiteral("export-dxf"),
                      [this]() { OnExportFlatPattern(); }, tr("Saves the flat pattern for a cutting machine")})}},
             {tr("Setup"),
              {large({QStringLiteral("sheetDefaultsButton"), tr("Sheet Metal\nDefaults"), QStringLiteral("sheet-defaults"),
                      [this]() { OnSheetMetalDefaults(); },
                      tr("Sets the thickness, bend radius, material and other values that the sheets of this part follow")})}}}),
        tr("Sheet Metal"));
    new FlatPatternTab(*ribbon_); // Belongs to the ribbon
}

std::optional<sheetmetal::FlatPattern> DesktopWorkspace::FlatPatternOfSelection() {
    const auto body = TargetBody(tr("Select a sheet metal part"));
    if (!body) {
        return std::nullopt;
    }
    auto pattern = document::FlatPatternOf(session_, *body);
    if (!pattern) {
        Refuse(QString::fromStdString(pattern.error));
        return std::nullopt;
    }
    return std::move(pattern.value);
}

void DesktopWorkspace::OnExportFlatPattern() {
    if (const auto pattern = FlatPatternOfSelection()) {
        SaveFlatPattern(*pattern);
    }
}

void DesktopWorkspace::SaveFlatPattern(const sheetmetal::FlatPattern& pattern) {
    const QString file = files::SaveFileName(
        this, tr("Export 1:1 Flat Pattern DXF"), QStringLiteral("flat_pattern.dxf"), tr("DXF Files (*.dxf)"));
    if (file.isEmpty()) {
        return;
    }
    ReportFile(WritePickedFile(file, [&](const std::filesystem::path& path) {
                   return sheetmetal::SheetMetalEngine::ExportFlatPatternDxf(pattern, path);
               }),
               tr("Exported the %1 × %2 flat pattern: %3")
                   .arg(viewport::LengthText(pattern.lengthMm, Unit(), 2), viewport::LengthText(pattern.widthMm, Unit(), 2), ShownFile(file)));
}

} // namespace spark3d::ui::desktop
