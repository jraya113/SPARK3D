#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "file_path.hpp"
#include "parameter_dialog.hpp"
#include "ribbon_builder.hpp"
#include "spark3d/document/feature_params.hpp"

#ifdef SPARK3D_HAS_SHEETMETAL
#include "spark3d/sheetmetal/sheetmetal_engine.hpp"
#endif

#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QMessageBox>
#include <QTabWidget>
#include <QToolButton>

namespace spark3d::ui::desktop {

void DesktopWorkspace::BuildSheetMetalTab() {
    const auto large = [this](const char* name, const QString& text, const char* icon, auto onClick) {
        return MakeLargeButton(this, {QString::fromLatin1(name), text, QString::fromLatin1(icon), onClick});
    };
    ribbon_->addTab(
        MakeRibbonTab(
            ribbon_,
            {{tr("Create"),
              {large("sheetFaceButton", tr("Face"), "plane", [this]() { OnSheetMetalFace(); }),
               large("sheetFlangeButton", tr("Flange"), "extrude", [this]() { OnSheetMetalFlange(); }),
               large("sheetHemButton", tr("Hem"), "fillet", [this]() { OnSheetMetalHem(); })}},
             {tr("Flat Pattern"),
              {large("flatPatternButton", tr("Flat\nPattern"), "rect", [this]() { OnShowFlatPattern(); }),
               large("flatPatternDxfButton", tr("Export\nDXF"), "stl", [this]() { OnExportFlatPattern(); })}}}),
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
    const auto body = TargetBody(tr("Select a sheet metal part first."));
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
    const auto body = TargetBody(tr("Select a sheet metal part first."));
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

void DesktopWorkspace::OnShowFlatPattern() {
#ifdef SPARK3D_HAS_SHEETMETAL
    QDialog dlg(this);
    dlg.setWindowTitle(tr("Sheet Metal Rule & Flat Pattern"));
    auto* form = new QFormLayout(&dlg);
    auto* thick = new QDoubleSpinBox(&dlg); thick->setRange(0.2, 20.0); thick->setValue(2.0); thick->setSuffix(QStringLiteral(" mm"));
    auto* rad = new QDoubleSpinBox(&dlg); rad->setRange(0.2, 30.0); rad->setValue(2.0); rad->setSuffix(QStringLiteral(" mm"));
    auto* kf = new QDoubleSpinBox(&dlg); kf->setRange(0.1, 0.9); kf->setSingleStep(0.02); kf->setValue(0.44);
    auto* baseLen = new QDoubleSpinBox(&dlg); baseLen->setRange(5.0, 1000.0); baseLen->setValue(100.0); baseLen->setSuffix(QStringLiteral(" mm"));
    auto* width = new QDoubleSpinBox(&dlg); width->setRange(5.0, 1000.0); width->setValue(50.0); width->setSuffix(QStringLiteral(" mm"));
    auto* leg = new QDoubleSpinBox(&dlg); leg->setRange(5.0, 500.0); leg->setValue(30.0); leg->setSuffix(QStringLiteral(" mm"));
    auto* ang = new QDoubleSpinBox(&dlg); ang->setRange(10.0, 180.0); ang->setValue(90.0); ang->setSuffix(QStringLiteral(" deg"));
    form->addRow(tr("Thickness (T):"), thick);
    form->addRow(tr("Bend Radius (R):"), rad);
    form->addRow(tr("K-Factor:"), kf);
    form->addRow(tr("Base Length:"), baseLen);
    form->addRow(tr("Width:"), width);
    form->addRow(tr("Flange Leg:"), leg);
    form->addRow(tr("Bend Angle:"), ang);
    auto* btns = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
    connect(btns, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    form->addRow(btns);
    if (dlg.exec() != QDialog::Accepted) return;

    sheetmetal::SheetMetalRule rule{thick->value(), rad->value(), kf->value(), 2.0, 3.0};
    sheetmetal::FlangeSpec fl;
    fl.id = "bend_1";
    fl.flangeLengthMm = leg->value();
    fl.bendAngleDeg = ang->value();
    const auto fp = sheetmetal::SheetMetalEngine::UnfoldFlatPattern(width->value(), baseLen->value(), {fl}, rule);
    if (!fp.ok) {
        QMessageBox::warning(this, tr("Flat Pattern"), QString::fromStdString(fp.error));
        return;
    }
    const auto& row = fp.value.bendTable[0];
    QMessageBox::information(this, tr("Flat Pattern Summary"),
        tr("Developed Length: %1 mm\nWidth: %2 mm\nBend Allowance (BA): %3 mm\nBend Deduction (BD): %4 mm\nK-Factor: %5")
            .arg(fp.value.developedLengthMm, 0, 'f', 3)
            .arg(fp.value.widthMm, 0, 'f', 2)
            .arg(row.bendAllowanceMm, 0, 'f', 3)
            .arg(row.bendDeductionMm, 0, 'f', 3)
            .arg(rule.kFactor, 0, 'f', 2));
#else
    emit StatusMessage(tr("Sheet Metal module unavailable."));
#endif
}

void DesktopWorkspace::OnExportFlatPattern() {
#ifdef SPARK3D_HAS_SHEETMETAL
    const QString out = QFileDialog::getSaveFileName(
        this, tr("Export 1:1 Flat Pattern DXF"), QStringLiteral("flat_pattern.dxf"), tr("DXF Files (*.dxf)"));
    if (out.isEmpty()) return;
    sheetmetal::SheetMetalRule rule;
    sheetmetal::FlangeSpec fl;
    fl.id = "bend_1";
    const auto fp = sheetmetal::SheetMetalEngine::UnfoldFlatPattern(50.0, 100.0, {fl}, rule);
    if (!fp.ok) return;
    const auto res = sheetmetal::SheetMetalEngine::ExportFlatPatternDxf(fp.value, ToPath(out));
    emit StatusMessage(res.ok ? tr("Exported 1:1 DXF with bend layers: %1").arg(out)
                              : QString::fromStdString(res.error));
#else
    emit StatusMessage(tr("Sheet Metal module unavailable."));
#endif
}

} // namespace spark3d::ui::desktop
