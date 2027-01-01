// Saves models in other formats.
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

#include <QFileDialog>
#include <QFileInfo>
#include <QRegularExpression>

#include <algorithm>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

using namespace detail;

void DesktopWorkspace::ExportBodies(const QString& title, const QString& ending, const std::vector<std::string>& bodies) {
#ifdef SPARK3D_HAS_PRESENTATION
    if (!RequireBodies()) {
        return;
    }
    const auto exported = bodies.empty() ? WeldCommands(*this).BodiesToExport() : std::optional(bodies);
    if (!exported) {
        return;
    }
    QStringList filters;
    QStringList endings;
    for (const auto& format : io::FileFormats()) {
        const QString usual = Text(format.endings.front());
        if (ending.isEmpty() || ending == usual) {
            endings << usual;
            // Only the binary form of glTF is written.
            filters << tr("%1 Files (%2)").arg(Text(format.name), format.kind == io::FileKind::Gltf
                                                                      ? QStringLiteral("*.glb")
                                                                      : Patterns(format));
        }
    }
    files::Dialog dialog(this, title, QString(), filters.join(QStringLiteral(";;")));
    dialog.setAcceptMode(QFileDialog::AcceptSave);
    dialog.SetEnding(endings.front());
    connect(&dialog, &QFileDialog::filterSelected, &dialog, [&](const QString& filter) {
        const auto index = std::max<qsizetype>(0, filters.indexOf(filter));
        dialog.SetEnding(endings[index]);
        const QStringList chosen = dialog.selectedFiles();
        if (!chosen.isEmpty() && !QFileInfo(chosen.front()).isDir()) {
            dialog.selectFile(QFileInfo(chosen.front()).completeBaseName() + QLatin1Char('.') + endings[index]);
        }
    });
    static const QRegularExpression kNotInNames(QStringLiteral("[\\\\/:*?\"<>|]")); // A body can have any name.
    const QString suggested = bodies.size() == 1 ? NameOfPart(bodies.front()).section(QLatin1Char(':'), 0, 0).replace(kNotInNames, QStringLiteral("_")) : documentName_;
    dialog.selectFile(suggested + QLatin1Char('.') + endings.front());
    if (dialog.exec() != QDialog::Accepted || dialog.selectedFiles().isEmpty()) {
        return;
    }
    const QString file = dialog.selectedFiles().front();
    const auto written = WriteBodies(file, *exported);
    if (!written) {
        Refuse(QString::fromStdString(written.error));
        return;
    }
    if (!written.value.empty()) {
        QStringList names;
        for (const auto& name : written.value) {
            names << QString::fromStdString(name);
        }
        Refuse(tr("Exported %1 without these meshes, which this format cannot hold: %2")
                   .arg(NameWithEnding(file), names.join(QStringLiteral(", "))));
        return;
    }
    ClearError();
    const auto count = exported->empty() ? session_.ListBodies().size() : exported->size();
    emit StatusMessage(count == 1 ? tr("Exported 1 body to %1.").arg(ShownFile(file)) : tr("Exported %1 bodies to %2.").arg(count).arg(ShownFile(file)));
#else
    static_cast<void>(title);
    static_cast<void>(ending);
    static_cast<void>(bodies);
    Refuse(tr("This build cannot export files."));
#endif
}

kernel::Result<std::vector<std::string>> DesktopWorkspace::WriteBodies([[maybe_unused]] const QString& file,
                                                                       [[maybe_unused]] const std::vector<std::string>& bodies) {
    using Out = kernel::Result<std::vector<std::string>>;
#ifdef SPARK3D_HAS_PRESENTATION
    const WaitCursor wait;
    std::vector<std::string> leftOut;
    const auto model = AnnotatedAssemblyOf(session_, documentName_.toStdString(), bodies, [this](const std::string& body) { return MaterialOfBody(body); });
    const auto written = WriteInBackground(this, tr("Export"), file, [&](const std::filesystem::path& path) {
        auto result = io::WriteModelFile(model, path);
        leftOut = std::move(result.value);
        return result.ok ? kernel::Result<bool>::Success(true) : kernel::Result<bool>::Failure(result.error);
    });
    return written ? Out::Success(std::move(leftOut)) : Out::Failure(written.error);
#else
    return Out::Failure("This build cannot export files");
#endif
}

void DesktopWorkspace::OnExportModel() {
    ExportBodies(tr("Export"));
}

void DesktopWorkspace::OnExportStl() {
    ExportBodies(tr("Export STL"), QStringLiteral("stl"));
}

void DesktopWorkspace::OnExportStep() {
    ExportBodies(tr("Export STEP"), QStringLiteral("step"));
}

} // namespace spark3d::ui::desktop
