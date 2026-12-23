#include "show_in_folder.hpp"

#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QUrl>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <shlobj.h>

#include <string>
#endif

namespace spark3d::ui::desktop {

bool ShowInFolder(const QString& file) {
    const QFileInfo info(file);
#ifdef _WIN32
    // Asks the shell itself, so that no program is started by name and no name goes through a command line.
    if (info.isFile()) {
        const std::wstring name = QDir::toNativeSeparators(info.absoluteFilePath()).toStdWString();
        if (auto* item = ILCreateFromPathW(name.c_str())) {
            const HRESULT result = SHOpenFolderAndSelectItems(item, 0, nullptr, 0);
            ILFree(item);
            if (SUCCEEDED(result)) {
                return true;
            }
        }
    }
#endif
    // Only a folder is opened, never something that could be a program.
    const QString folder = info.absolutePath();
    return QFileInfo(folder).isDir() && QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
}

} // namespace spark3d::ui::desktop
