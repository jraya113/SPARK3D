// Turns an imported mesh into a solid.
#include "mesh_conversion.hpp"
#include "model_file_parts.hpp"

#include "background_work.hpp"
#include "file_dialogs.hpp"
#include "material_catalog.hpp"
#include "own_files.hpp"
#include "parameter_dialog.hpp"
#include "picked_file.hpp"
#include "weld_commands.hpp"
#include "spark3d/document/body_materials.hpp"
#include "spark3d/document/browser_notes.hpp"
#include "spark3d/document/imported_body.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/process/native_cad_reader.hpp"
#include "spark3d/process/temporary_folder.hpp"
#ifdef SPARK3D_HAS_RECOGNITION
#include "spark3d/recognition/design_history.hpp"
#endif
#include "spark3d/ui/desktop/desktop_workspace.hpp"
#include "spark3d/viewport/measurement.hpp"

#ifdef SPARK3D_HAS_PRESENTATION
#include "document_exports.hpp"
#include "spark3d/io/file_formats.hpp"
#endif

#include <QGuiApplication>
#include <QLabel>
#include <QLocale>

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <memory>
#include <string>

namespace spark3d::ui::desktop {

using namespace detail;

void DesktopWorkspace::OnMeshToSolid() {
    const auto body = TargetBody(tr("Select a mesh"));
    if (!body) {
        return;
    }
    const auto features = session_.ListFeatures();
    const auto source = std::find_if(features.begin(), features.end(), [&body](const auto& f) {
        return f.type == document::FeatureType::ImportedBody && f.outputBodyId == *body && f.importedBrep;
    });
    const auto shape = source == features.end()
                           ? kernel::Result<kernel::Shape>::Failure("not imported")
                           : kernel::KernelAdapter::DeserializeBrep(*source->importedBrep);
    if (!shape || !kernel::IsMesh(shape.value)) {
        Refuse(tr("%1 is not a mesh.").arg(QString::fromStdString(*body)));
        return;
    }

    auto mesh = kernel::TrianglesOf(shape.value);
    const std::size_t before = mesh.corners.size();
    std::size_t target = 0;
    if (before > static_cast<std::size_t>(kUsualTriangles)) {
        const std::size_t faces = kernel::EstimateFaces(mesh);
        ParameterDialog dlg(tr("Convert to Solid"), this);
        const auto simplify = AddSimplify(dlg, before, faces > kernel::kMaxFacesOfMeshSolid);
        const QString limit = DescribeTooManyFaces(faces);
        dlg.AddNote(QStringLiteral("meshSize"))
            ->setText(tr("%1 triangles").arg(QLocale().toString(static_cast<qulonglong>(before))) +
                      (limit.isEmpty() ? QString() : QLatin1Char('\n') + limit));
        if (!dlg.Run()) {
            return;
        }
        target = simplify.Target();
    }

    kernel::ClosedGaps gaps;
    auto brep = kernel::Result<std::string>::Failure({});
    const auto build = [&](const std::atomic<bool>&) {
        if (target > 0) {
            mesh = kernel::SimplifyMesh(mesh, target);
        }
        const auto solid = kernel::SolidFromMesh(mesh, kernel::kMaxFacesOfMeshSolid, &gaps);
        brep = solid ? kernel::KernelAdapter::SerializeBrep(solid.value) : kernel::Result<std::string>::Failure(solid.error);
    };
    if (!BuildSolids(this, tr("Convert to Solid"), before, build)) {
        return;
    }
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    auto changed = document::CommandResult::Failure("Convert to Solid", brep.error);
    if (brep) {
        auto f = *source;
        f.importedBrep = std::make_shared<const std::string>(brep.value);
        changed = session_.UpdateFeature(f);
    }
    QGuiApplication::restoreOverrideCursor();
    if (!changed.ok) {
        Refuse(QString::fromStdString(changed.error));
        return;
    }
    ClearError();
    emit DocumentMutated();
    emit StatusMessage(tr("Converted %1 to a solid with %2 faces.")
                           .arg(QString::fromStdString(*body))
                           .arg(session_.ListFaces(*body).size()) +
                       (target > 0 ? DescribeSimplified(before, mesh.corners.size()) : QString()) + DescribeGaps(gaps, Unit()));
}

} // namespace spark3d::ui::desktop
