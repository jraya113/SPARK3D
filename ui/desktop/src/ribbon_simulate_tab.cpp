#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "file_dialogs.hpp"
#include "file_path.hpp"
#include "parameter_dialog.hpp"
#include "ribbon_builder.hpp"
#ifdef SPARK3D_HAS_SIMULATION
#include "simulation.hpp"
#endif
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
#include <QTreeWidget>

#include <string>
#include <vector>

namespace spark3d::ui::desktop {

void DesktopWorkspace::BuildSimulateTab() {
    auto* mesh = MakeLargeButton(this, {QStringLiteral("meshButton"), tr("Export\nMesh"), QStringLiteral("mesh"),
                                        [this]() { OnMesh(); }, tr("Saves the elements of a body for another simulation program")});
#ifndef SPARK3D_HAS_MESHING
    mesh->setEnabled(false);
    mesh->setToolTip(tr("This build does not include Gmsh."));
#endif
    std::vector<RibbonGroup> groups;
#ifdef SPARK3D_HAS_SIMULATION
    simulation_ = new Simulation(*this);
    groups = simulation_->BuildRibbon(this);
#endif
    groups.push_back({tr("Export"), {mesh}});
    simulateTabIndex_ = ribbon_->addTab(MakeRibbonTab(ribbon_, groups), tr("Simulate"));
}

#ifdef SPARK3D_HAS_SIMULATION

void DesktopWorkspace::ShowSimulation(bool show) {
    simulation_->ShowTab(show && viewport_);
}

std::string DesktopWorkspace::SaveSimulation() const {
    return simulation_->Save();
}

std::string DesktopWorkspace::LoadSimulation(const std::string& text) {
    return simulation_->Load(text);
}

bool DesktopWorkspace::SimulationIsModified() const {
    return simulation_ && simulation_->IsModified();
}

void DesktopWorkspace::MarkSimulationSaved() {
    simulation_->MarkSaved();
}

bool DesktopWorkspace::UndoSimulation(bool redo) {
    if (ribbon_->currentIndex() != simulateTabIndex_) {
        return false;
    }
    simulation_->Undo(redo);
    return true;
}

bool DesktopWorkspace::DeleteInSimulation() {
    return modelBrowser_->hasFocus() && simulation_->DeleteBrowserItem(modelBrowser_->currentItem());
}

#else

void DesktopWorkspace::ShowSimulation(bool) {}

std::string DesktopWorkspace::SaveSimulation() const {
    return unusedSimulation_;
}

std::string DesktopWorkspace::LoadSimulation(const std::string& text) {
    unusedSimulation_ = text;
    return {};
}

bool DesktopWorkspace::SimulationIsModified() const {
    return false;
}

void DesktopWorkspace::MarkSimulationSaved() {}

bool DesktopWorkspace::UndoSimulation(bool) {
    return false;
}

bool DesktopWorkspace::DeleteInSimulation() {
    return false;
}

#endif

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
    const QString file = files::SaveFileName(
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
                           .arg(ShownFile(file)));
#endif
}

} // namespace spark3d::ui::desktop
