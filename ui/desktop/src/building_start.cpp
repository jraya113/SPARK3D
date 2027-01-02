// How a building gets into a document of its own, and into the other programs of the family.
#include "building_controller.hpp"

#include "background_work.hpp"
#include "document_address.hpp"
#include "parameter_dialog.hpp"
#include "picked_file.hpp"
#include "ribbon_builder.hpp"
#include "spark3d/bim_engines/building_files.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"
#include "spark3d/ui/shell/program_setup.hpp"

#include <QFileInfo>
#include <QMessageBox>

#include <atomic>
#include <filesystem>
#include <utility>

namespace spark3d::ui::desktop {

using bim::IfcDocument;
using programs::Program;

void BuildingController::StartInNewDocument() {
    if (workspace_.StartNewDocument(tr("Building%1"))) {
        Run("bim.new");
    }
}

bool BuildingController::OpenFile(const QString& file) {
    workspace_.ClearDocument(tr("Building%1"));
    workspace_.documentName_ = QFileInfo(ShownFile(file)).completeBaseName();
    workspace_.MarkSaved(); // Nothing is in it yet.
    workspace_.GoToTab(index_);
    return Take(file);
}

bool BuildingController::Take(const QString& file) {
    const PickedFile picked(file);
    if (!picked.Error().isEmpty()) {
        workspace_.Refuse(picked.Error());
        return false;
    }
    const std::filesystem::path path(picked.ReadablePath().toStdU16String());
    bim::Result<IfcDocument> read;
    if (!RunInBackground(&workspace_, tr("Open Building"), tr("Reading %1…").arg(ShownFile(file)), QStringLiteral("buildingProgress"),
                         [&, program = workspace_.DwgProgram()](const std::atomic<bool>&) { read = bim_engines::OpenBuilding(path, program); })) {
        return false;
    }
    if (!read) {
        workspace_.Refuse(tr("%1 could not be opened: %2").arg(ShownFile(file), QString::fromStdString(read.error)));
        return false;
    }
    if (!Replace(read.value, tr("Opened a building with %1 parts.").arg(read.value.Elements().size()))) {
        return false;
    }
    if (!read.value.ImportNotes().empty()) {
        QStringList notes;
        for (const auto& note : read.value.ImportNotes()) {
            notes << QString::fromStdString(note);
        }
        QMessageBox box(QMessageBox::Information, tr("Open Building"), tr("Some of the file could not be read."), QMessageBox::Ok, ParameterDialog::HostOr(&workspace_));
        box.setObjectName(QStringLiteral("buildingNotes"));
        box.setInformativeText(notes.mid(0, 8).join(QLatin1Char('\n')));
        box.setDetailedText(notes.join(QLatin1Char('\n')));
        box.exec();
    }
    return true;
}

programs::Program BuildingController::OtherProgram() {
    return shell::CurrentSetup().buildingsFirst ? Program::Spark3d : Program::SparkBuild;
}

QWidget* BuildingController::MakeProgramButtons() {
    auto other = workspace_.CommandItem("openInOtherButton", tr("Open in %1").arg(NameOf(OtherProgram())), "bim.open_other",
                                        tr("Saves this document and opens it in %1").arg(NameOf(OtherProgram())));
    other.icon = shell::CurrentSetup().buildingsFirst ? QStringLiteral("part") : QStringLiteral("building");
    return MakeSmallButtons(&workspace_, {std::move(other), workspace_.CommandItem("openBuildingInInstructorButton", tr("Open in %1").arg(NameOf(Program::Instructor)), "bim.open_instructor",
                                                                                   tr("Saves the building as a STEP file beside the document and opens it in %1, for work instructions").arg(NameOf(Program::Instructor)))});
}

void BuildingController::OpenInOther() {
    if ((workspace_.IsModified() || workspace_.documentPath_.isEmpty()) && !workspace_.OnSave()) {
        return; // The other program reads the file.
    }
    Hand(OtherProgram(), FileWith(workspace_.documentPath_));
}

void BuildingController::OpenInInstructor() {
    if (workspace_.documentPath_.isEmpty() && !workspace_.OnSave()) {
        return; // The file for the other program goes beside the document.
    }
    const QString title = tr("Open in %1").arg(NameOf(Program::Instructor));
    const QFileInfo document(FileWith(workspace_.documentPath_));
    const QString file = document.dir().filePath(document.completeBaseName() + QStringLiteral(".step"));
    if (QFileInfo::exists(file) && QMessageBox::question(ParameterDialog::HostOr(&workspace_), title,
                                                         tr("Replace %1 with the building as it is now?").arg(QFileInfo(file).fileName())) != QMessageBox::Yes) {
        return;
    }
    const auto building = coordination_->Counted(*record_.Building());
    bim::Result<bool> saved;
    if (!RunInBackground(&workspace_, title, tr("Writing %1…").arg(QFileInfo(file).fileName()), QStringLiteral("buildingProgress"),
                         [&](const std::atomic<bool>&) { saved = bim_engines::SaveBuilding(building, std::filesystem::path(file.toStdU16String())); })) {
        return;
    }
    if (!saved) {
        workspace_.Refuse(tr("%1 could not be written: %2").arg(ShownFile(file), QString::fromStdString(saved.error)));
        return;
    }
    Hand(Program::Instructor, file);
}

void BuildingController::Hand(Program program, const QString& file) {
    const QString path = FindProgram(program);
    if (path.isEmpty()) {
        workspace_.Refuse(tr("%1 was not found on this computer. Install it, or choose its place on the View tab of the program Spark Vault.").arg(NameOf(program)));
    } else if (!starter_(path, file)) {
        workspace_.Refuse(tr("%1 did not start: %2").arg(NameOf(program), ShownFile(path)));
    } else {
        emit workspace_.StatusMessage(tr("Opening %1 in %2.").arg(QFileInfo(file).fileName(), NameOf(program)));
    }
}

} // namespace spark3d::ui::desktop
