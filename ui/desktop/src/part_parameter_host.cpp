#include "part_parameter_host.hpp"

#include "disk_changes.hpp"
#include "document_address.hpp"
#include "file_contents.hpp"
#include "parameter_dialog.hpp"
#include "part_parameter_controller.hpp"
#include "picked_file.hpp"
#include "stale_documents.hpp"
#include "spark3d/document/document_file.hpp"

#include <QFileInfo>

namespace spark3d::ui::desktop {

void DesktopWorkspace::PartParameterHost::Build(DesktopWorkspace& w) {
    PartParameterController::Host host;
    host.isBusy = [&w]() { return ParameterDialog::Current() || !w.session_.EditedFeatureId().empty() || w.inSketch_; };
    host.documentKey = [&w]() { return w.recoveryKey_; };
    host.isOpen = [&w](const QString& file) { return w.DocumentAt(file) != nullptr; };
    host.changeOpen = [&w](const QString& file, const document::PartChange& change) {
        auto done = document::CommandResult::Failure("PartParameters", tr("The open sketch has to be finished first.").toStdString());
        static_cast<void>(w.WithDocument(w.DocumentAt(file), [&]() {
            done = document::ChangePart(w.session_, change);
            return done.ok;
        }));
        return done;
    };
    host.saveOpen = [&w](const QString& file) { return w.WithDocument(w.DocumentAt(file), [&w]() { return w.OnSave(); }); };
    host.whyNotWritable = [&w](const QString& file) {
        if (!QFileInfo(CorePath(FileWith(file))).isWritable()) {
            return tr("%1 is read-only, so its sizes cannot change here.").arg(ShownFile(file));
        }
        return FileContents(w).MayChange(file) ? QString() : tr("%1 cannot be changed now.").arg(ShownFile(file));
    };
    host.mayReplace = [&w](const QString& file) {
        return DiskChanges::Ask(file, tr("To keep them, close the assembly without saving it, open it again, and change the size there."), &w);
    };
    host.write = [](const QString& file, const document::DocumentState& state) {
        const auto saved = WritePickedFile(file, [&](const auto& path) { return document::SaveDocument(state, path); });
        return saved ? QString() : tr("%1 was not saved. %2").arg(ShownFile(file), QString::fromStdString(saved.error));
    };
    host.changed = [&w]() { emit w.DocumentMutated(); };
    host.tell = [&w](const QString& text) { emit w.StatusMessage(text); };
    host.refuse = [&w](const QString& text) { w.Refuse(text); };
    auto* controller = new PartParameterController(w.session_, w.components_, std::move(host), &w);
    connect(&w, &DesktopWorkspace::DocumentMutated, controller, &PartParameterController::FollowLater);
}

void DesktopWorkspace::PartParameterHost::DropUnused(DesktopWorkspace& w) {
    std::vector<std::shared_ptr<const document::ComponentPart>> used;
    const auto add = [&](const std::vector<document::FeatureNode>& features) {
        for (const auto& f : features) {
            if (f.component && !f.notLoaded) {
                used.push_back(f.component);
            }
        }
    };
    add(w.session_.ListFeatures());
    for (const auto& part : w.findChild<StaleDocuments*>()->AllParts()) { // The other documents are set aside.
        used.push_back(part);
    }
    w.findChild<PartParameterController*>()->DropUnused(used);
}

} // namespace spark3d::ui::desktop
