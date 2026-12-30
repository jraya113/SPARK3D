// The revisions of the documents in one file. The file itself works them out, see package::RaiseRevisions.
#include "document_address.hpp"
#include "file_contents.hpp"
#include "file_path.hpp"
#include "picked_file.hpp"
#include "spark3d/document/project_properties.hpp"
#include "spark3d/package/revisions.hpp"

#include <QMessageBox>

namespace spark3d::ui::desktop {

void DesktopWorkspace::FileContents::TakeRevision() const {
    auto& w = workspace_;
    if (w.documentPath_.isEmpty() || IsFileAddress(CorePath(w.documentPath_)) || w.drawingFile_ || w.presentation_) {
        return;
    }
    const auto revision = package::RevisionOfReleased(ToPath(CorePath(w.documentPath_)));
    auto properties = document::ParseProjectProperties(w.session_.Record(document::kProjectRecord));
    if (revision.empty() || properties.revision == revision) {
        return;
    }
    const bool wasModified = w.IsModified();
    properties.revision = revision;
    if (document::StoreProjectProperties(w.session_, properties).ok && !wasModified) {
        w.MarkSaved(); // The file has it already.
    }
}

QString DesktopWorkspace::FileContents::Release(QWidget* parent, const document::ContainedDocument& chosen) const {
    const QString file = QString::fromStdString(chosen.file);
    const QString name = QString::fromStdString(chosen.name);
    if (chosen.kind == package::Kind::Presentation) {
        return tr("Choose a part, an assembly or a drawing. A presentation has no revision.");
    }
    if (IsInVault(FileWith(file))) {
        return tr("This file is in the vault, so it is released there with everything in it.");
    }
    if (const QString problem = Prepare(parent, file); !problem.isEmpty()) {
        return problem;
    }
    if (QMessageBox::question(parent, tr("Release"),
                              tr("Release %1 and everything that it uses from this file? The next change to one of them then starts a new revision of it, "
                                 "and of the assemblies around it.")
                                  .arg(name),
                              QMessageBox::Yes | QMessageBox::No, QMessageBox::Yes) != QMessageBox::Yes) {
        return {};
    }
    const auto released = WritePickedFile(file, [](const std::filesystem::path& path) {
        const auto problem = package::Release(path);
        return problem.empty() ? kernel::Result<bool>::Success(true) : kernel::Result<bool>::Failure(problem);
    });
    if (!released) {
        return QString::fromStdString(released.error);
    }
    for (const auto& path : OpenIn(file, false)) {
        workspace_.WithDocument(workspace_.DocumentAt(path), [this]() {
            TakeRevision();
            return true;
        });
    }
    const auto revisions = package::RevisionsIn(package::FileOf(ToPath(file)));
    const auto now = revisions.find(chosen.inside);
    return now == revisions.end() ? QString() : tr("Released %1, revision %2.").arg(name, QString::fromStdString(now->second.now));
}

} // namespace spark3d::ui::desktop
