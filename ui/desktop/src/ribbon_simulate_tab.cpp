#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "file_path.hpp"
#include "parameter_dialog.hpp"
#include "ribbon_builder.hpp"
#include "spark3d/kernel/mesh_shape.hpp"

#ifdef SPARK3D_HAS_MESHING
#include "spark3d/meshing/gmsh_mesher.hpp"
#endif

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QGuiApplication>
#include <QLabel>
#include <QTabWidget>
#include <QToolButton>

namespace spark3d::ui::desktop {

void DesktopWorkspace::BuildSimulateTab() {
    auto* mesh = MakeLargeButton(this, {QStringLiteral("meshButton"), tr("Mesh\n(Gmsh)"), QStringLiteral("mesh"),
                                        [this]() { OnMesh(); }, {}});
#ifndef SPARK3D_HAS_MESHING
    mesh->setEnabled(false);
    mesh->setToolTip(tr("This build does not include Gmsh."));
#endif
    // Stays disabled until a solver result can be loaded: never show placeholder values here.
    auto* stress = MakeLargeButton(this, tr("Stress\nField"), QStringLiteral("stress"));
    stress->setObjectName(QStringLiteral("stressFieldButton"));
    stress->setEnabled(false);
    stress->setToolTip(tr("Not available yet: no solver results can be loaded."));
    ribbon_->addTab(MakeRibbonTab(ribbon_, {{tr("Mesh"), {mesh}}, {tr("Results"), {stress}}}), tr("Simulate"));
}

void DesktopWorkspace::OnMesh() {
#ifdef SPARK3D_HAS_MESHING
    const auto body = TargetBody(tr("Select the body to mesh"));
    if (!body) {
        return;
    }
    if (const auto shape = session_.GetBodyShape(*body); shape && kernel::IsMesh(shape.value)) {
        Refuse(tr("%1 is a mesh. Convert it to a solid first.").arg(QString::fromStdString(*body)));
        return;
    }
    ParameterDialog dlg(tr("Gmsh Mesh Settings"), this);
    const auto* size = dlg.AddLength(QStringLiteral("size"), tr("Target Element Size:"), 3.0, 0.2, 50.0);
    const auto* format = dlg.AddChoice(QStringLiteral("format"), tr("Mesh file:"),
                                       {tr("CalculiX, quadratic (.inp)"), tr("OpenFOAM, linear (.msh)")});
    if (!dlg.Run()) {
        return;
    }
    const bool calculix = format->currentIndex() == 0;
    const QString file = QFileDialog::getSaveFileName(
        this, tr("Save Mesh"), calculix ? QStringLiteral("mesh.inp") : QStringLiteral("mesh.msh"),
        calculix ? tr("CalculiX Mesh (*.inp)") : tr("Gmsh Mesh (*.msh)"));
    if (file.isEmpty()) {
        return;
    }
    const auto shape = session_.GetBodyShape(*body);
    if (!shape) {
        Refuse(QString::fromStdString(shape.error));
        return;
    }
    meshing::MeshOptions options;
    options.minSize = size->value() * 0.5;
    options.maxSize = size->value();
    options.elementOrder = calculix ? 2 : 1;
    options.format = calculix ? meshing::MeshExportFormat::CalculixInp : meshing::MeshExportFormat::OpenFoamMsh22;
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    const auto mesh = meshing::GmshMesher::MeshShapeToFile(shape.value, ToPath(file), options);
    QGuiApplication::restoreOverrideCursor();
    if (!mesh) {
        Refuse(QString::fromStdString(mesh.error));
        return;
    }
    ClearError();
    emit StatusMessage(tr("Meshed %1: %2 nodes, %3 elements, saved to %4.")
                           .arg(QString::fromStdString(*body))
                           .arg(mesh.value.nodeCount)
                           .arg(mesh.value.elementCount)
                           .arg(file));
#endif
}

} // namespace spark3d::ui::desktop
