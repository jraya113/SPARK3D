#include "disk_changes.hpp"

#include "file_path.hpp"
#include "picked_file.hpp"
#include "spark3d/package/documents.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QMessageBox>
#include <QPushButton>
#include <QThread>

#include <algorithm>
#include <filesystem>
#include <optional>

namespace spark3d::ui::desktop {

namespace {

std::optional<std::uint64_t> StampNow(const QString& file) {
    const QString path = CorePath(file);
    return path.isEmpty() ? std::nullopt : package::StampOf(ToPath(path));
}

QString KeyOf(const QString& file) { return QDir::cleanPath(QDir::fromNativeSeparators(file)); }

std::filesystem::path FileOn(const QString& document) { return package::FileOf(ToPath(CorePath(document))); }

/// One for each main window. Only the thread of the windows uses this.
std::vector<DiskChanges*>& All() {
    static std::vector<DiskChanges*> all;
    return all;
}

} // namespace

DiskChanges::DiskChanges(QObject* parent) : QObject(parent) { All().push_back(this); }

DiskChanges::~DiskChanges() { std::erase(All(), this); }

void DiskChanges::Note(const QString& file) {
    if (const auto stamp = StampNow(file)) {
        seen_[KeyOf(file)] = *stamp;
    } else {
        seen_.erase(KeyOf(file));
    }
}

bool DiskChanges::HasChanged(const QString& file) const {
    const auto seen = seen_.find(KeyOf(file));
    if (seen == seen_.end()) {
        return false;
    }
    const auto now = StampNow(file);
    return now && *now != seen->second; // Saving brings a file back that is gone.
}

bool DiskChanges::MayReplace(const QString& file, QWidget* parent) const {
    return !HasChanged(file) || Ask(file, tr("To keep both, save your work under another name, or close it and open the file again."), parent);
}

bool DiskChanges::Ask(const QString& file, const QString& advice, QWidget* parent) {
    QMessageBox box(QMessageBox::Warning, tr("Save"),
                    tr("%1 was changed by something else after you opened it here.").arg(NameWithEnding(file)), QMessageBox::Cancel, parent);
    box.setObjectName(QStringLiteral("diskChangesGuard"));
    box.setInformativeText(tr("Saving would undo those changes, such as new properties or a newer version from the vault. %1").arg(advice));
    const auto* replace = box.addButton(tr("Save Anyway"), QMessageBox::DestructiveRole);
    box.setDefaultButton(QMessageBox::Cancel);
    box.exec();
    return box.clickedButton() == replace;
}

OwnWrite::OwnWrite(const QString& file) {
    const auto* app = QCoreApplication::instance();
    if (!app || QThread::currentThread() != app->thread()) {
        return; // Work in the background writes files of its own, and never one that is open.
    }
    const auto written = FileOn(file);
    for (auto* changes : All()) {
        for (const auto& [document, stamp] : changes->seen_) {
            if (FileOn(document) == written && !changes->HasChanged(document)) {
                unchanged_.emplace_back(changes, document);
            }
        }
    }
}

OwnWrite::~OwnWrite() {
    for (const auto& [changes, document] : unchanged_) {
        if (changes) {
            changes->Note(document);
        }
    }
}

} // namespace spark3d::ui::desktop
