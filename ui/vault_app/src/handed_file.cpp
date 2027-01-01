#include "handed_file.hpp"

#include "file_path.hpp"
#include "own_files.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/file_contents.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>

#include <algorithm>

namespace spark3d::ui::vault_app {

namespace {

QString Tr(const char* text) {
    return QCoreApplication::translate("spark3d::ui::vault_app::HandedFile", text);
}

} // namespace

HandedFile HandOver(const QString& file, const QString& folder) {
    const QFileInfo info(file);
    HandedFile alone{file, info.isWritable(), {}, {}};
    if (desktop::OwnFileOf(file) == package::OwnFile::None) {
        return alone;
    }
    const auto document = document::ComponentFileName(desktop::ToPath(file));
    const auto contents = document::ListContents(document);
    if (!contents.ok) {
        return alone; // The other app says what is wrong with it.
    }
    if (std::ranges::all_of(contents.value, [](const auto& part) { return part.links.empty(); })) {
        return alone;
    }
    // Only the last one is kept. The other app has read the one before.
    QDir place(folder);
    static_cast<void>(place.removeRecursively());
    if (!place.mkpath(QStringLiteral("."))) {
        return {{}, false, {}, Tr("There is no place for a copy of %1.").arg(info.fileName())};
    }
    const QString copy = place.filePath(info.fileName());
    const auto copied = document::CopyOut(document, document::ComponentFileName(desktop::ToPath(copy)), [](const std::string&) { return true; });
    if (!copied.ok) {
        return {{}, false, {}, QString::fromStdString(copied.error)};
    }
    return {copy, false, Tr("%1 uses other files, so this is a copy to look at. Change it with Spark Vault inside Spark Designer.").arg(info.fileName()), {}};
}

} // namespace spark3d::ui::vault_app
