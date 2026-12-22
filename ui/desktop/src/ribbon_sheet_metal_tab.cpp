#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "parameter_dialog.hpp"
#include "picked_file.hpp"
#include "ribbon_builder.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/sheet_metal_body.hpp"

#ifdef SPARK3D_HAS_SHEETMETAL
#include "spark3d/sheetmetal/sheetmetal_engine.hpp"
#endif

#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QLabel>
#include <QMessageBox>
#include <QTabWidget>
#include <QToolButton>

namespace spark3d::ui::desktop {

void DesktopWorkspace::BuildSheetMetalTab() {
    const auto large = [this](const char* name, const QString& text, const char* icon, auto onClick) {
        return MakeLargeButton(this, {QString::fromLatin1(name), text, QString::fromLatin1(icon), onClick, {}});
    };
    ribbon_->addTab(
        MakeRibbonTab(
            ribbon_,
            {{tr("Create"),
              {large("sheetFaceButton", tr("Face"), "sheet-face", [this]() { OnSheetMetalFace(); }),
               large("sheetFlangeButton", tr("Flange"), "sheet-flange", [this]() { OnSheetMetalFlange(); }),
               large("sheetHemButton", tr("Hem"), "sheet-hem", [this]() { OnSheetMetalHem(); })}},
             {tr("Flat Pattern"),
              {large("flatPatternButton", tr("Flat\nPattern"), "flat-pattern", [this]() { OnShowFlatPattern(); }),
               large("flatPatternDxfButton", tr("Export\nDXF"), "export-dxf", [this]() { OnExportFlatPattern(); })}}}),
        tr("Sheet Metal"));
}

void DesktopWorkspace::OnSheetMetalFace() {
    ParameterDialog dlg(tr("Sheet Metal — Base Face"), this);
    const auto* width = dlg.AddLength(QStringLiteral("width"), tr("Width:"), 80.0, 5.0, 1000.0);
    const auto* length = dlg.AddLength(QStringLiteral("length"), tr("Length:"), 120.0, 5.0, 1000.0);
    const auto* thickness = dlg.AddLength(QStringLiteral("thickness"), tr("Thickness:"), 2.0, 0.2, 20.0);
    const auto* bendRadius = dlg.AddLength(QStringLiteral("bendRadius"), tr("Bend Radius:"), 2.0, 0.2, 30.0);
    const auto* kFactor = dlg.AddRatio(QStringLiteral("kFactor"), tr("K-Factor:"), 0.44, 0.1, 0.9);
    if (!dlg.Run()) {
        return;
    }
    auto f = NewFeature(document::FeatureType::SheetMetalFace, "Sheet Metal Face");
    f.origin = FreeSpot();
    f.parameters = {{document::param::kWidth, width->value()},
                    {document::param::kLength, length->value()},
                    {document::param::kThickness, thickness->value()},
                    {document::param::kBendRadius, bendRadius->value()},
                    {document::param::kKFactor, kFactor->value()}};
    Commit(f, tr("Created sheet metal face."));
}

void DesktopWorkspace::OnSheetMetalFlange() {
    const auto body = TargetBody(tr("Select a sheet metal part"));
    if (!body) {
        return;
    }
    ParameterDialog dlg(tr("Sheet Metal — Edge Flange"), this);
    const auto* length = dlg.AddLength(QStringLiteral("length"), tr("Flange Height:"), 30.0, 5.0, 500.0);
    const auto* angle = dlg.AddAngle(QStringLiteral("angle"), tr("Bend Angle:"), 90.0, 10.0, 175.0);
    if (!dlg.Run()) {
        return;
    }
    auto f = NewFeature(document::FeatureType::SheetMetalFlange, "Flange");
    f.targetBodyId = *body;
    f.parameters = {{document::param::kLength, length->value()}, {document::param::kAngleDeg, angle->value()}};
    Commit(f, tr("Added a flange at the end of the sheet."));
}

void DesktopWorkspace::OnSheetMetalHem() {
    const auto body = TargetBody(tr("Select a sheet metal part"));
    if (!body) {
        return;
    }
    ParameterDialog dlg(tr("Sheet Metal — Hem"), this);
    const auto* length = dlg.AddLength(QStringLiteral("length"), tr("Hem Length:"), 12.0, 3.0, 100.0);
    const auto* gap = dlg.AddLength(QStringLiteral("gap"), tr("Hem Gap:"), 0.5, 0.1, 20.0);
    if (!dlg.Run()) {
        return;
    }
    auto f = NewFeature(document::FeatureType::SheetMetalHem, "Hem");
    f.targetBodyId = *body;
    f.parameters = {{document::param::kLength, length->value()}, {document::param::kGap, gap->value()}};
    Commit(f, tr("Added a hem at the end of the sheet."));
}

#ifdef SPARK3D_HAS_SHEETMETAL
std::optional<sheetmetal::FlatPattern2D> DesktopWorkspace::FlatPatternOfSelection() {
    const auto body = TargetBody(tr("Select a sheet metal part"));
    if (!body) {
        return std::nullopt;
    }
    const auto sheet = document::DescribeSheetMetalBody(session_.ListFeatures(), *body);
    if (!sheet) {
        Refuse(QString::fromStdString(sheet.error));
        return std::nullopt;
    }
    if (!sheet.value.otherFeature.empty()) {
        Refuse(tr("The flat pattern would leave out \"%1\". Only a sheet with a flange or a hem can be unfolded.")
                   .arg(QString::fromStdString(sheet.value.otherFeature)));
        return std::nullopt;
    }
    auto pattern = sheetmetal::SheetMetalEngine::UnfoldFlatPattern(
        sheet.value.widthMm, sheet.value.lengthMm, sheet.value.flanges, sheet.value.rule);
    if (!pattern) {
        Refuse(QString::fromStdString(pattern.error));
        return std::nullopt;
    }
    return std::move(pattern.value);
}
#endif

void DesktopWorkspace::OnShowFlatPattern() {
#ifdef SPARK3D_HAS_SHEETMETAL
    const auto pattern = FlatPatternOfSelection();
    if (!pattern) {
        return;
    }
    QString text = tr("Flat size: %1 × %2 mm, %3 mm thick\nK-factor: %4\n")
                       .arg(pattern->widthMm, 0, 'f', 2)
                       .arg(pattern->developedLengthMm, 0, 'f', 3)
                       .arg(pattern->thicknessMm, 0, 'f', 2)
                       .arg(pattern->kFactor, 0, 'f', 2);
    for (const auto& bend : pattern->bendTable) {
        text += tr("%1: %2° at radius %3 mm, bend allowance %4 mm, bend deduction %5 mm\n")
                    .arg(QString::fromStdString(bend.bendId))
                    .arg(bend.angleDeg, 0, 'f', 1)
                    .arg(bend.radiusMm, 0, 'f', 2)
                    .arg(bend.bendAllowanceMm, 0, 'f', 3)
                    .arg(bend.bendDeductionMm, 0, 'f', 3);
    }
    ClearError();
    QMessageBox::information(this, tr("Flat Pattern"), text);
#else
    Refuse(tr("Sheet Metal module unavailable."));
#endif
}

void DesktopWorkspace::OnExportFlatPattern() {
#ifdef SPARK3D_HAS_SHEETMETAL
    const auto pattern = FlatPatternOfSelection();
    if (!pattern) {
        return;
    }
    const QString file = QFileDialog::getSaveFileName(
        this, tr("Export 1:1 Flat Pattern DXF"), QStringLiteral("flat_pattern.dxf"), tr("DXF Files (*.dxf)"));
    if (file.isEmpty()) {
        return;
    }
    ReportFile(WritePickedFile(file, [&](const std::filesystem::path& path) {
                   return sheetmetal::SheetMetalEngine::ExportFlatPatternDxf(*pattern, path);
               }),
               tr("Exported the %1 × %2 mm flat pattern: %3")
                   .arg(pattern->widthMm, 0, 'f', 2)
                   .arg(pattern->developedLengthMm, 0, 'f', 2)
                   .arg(file));
#else
    Refuse(tr("Sheet Metal module unavailable."));
#endif
}

} // namespace spark3d::ui::desktop
