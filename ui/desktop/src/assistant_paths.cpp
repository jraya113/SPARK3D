#include "assistant_paths.hpp"

#include "file_path.hpp"
#include "spark3d/package/linked_file.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"
#ifdef SPARK3D_HAS_PDM
#include "spark3d/services/pdm/workspace.hpp"
#endif

#include <QDir>
#include <QFileInfo>

#include <algorithm>

namespace spark3d::ui::desktop {

namespace {

QString Tr(const char* text) {
    return DesktopWorkspace::tr(text);
}

} // namespace

std::string ServerBehind(const QString& path) {
    const std::string server = package::ServerOf(path.toStdString());
    return server.empty() ? package::ServerOf(QDir::cleanPath(QDir::fromNativeSeparators(path)).toStdString()) : server;
}

WantedPath WantedFile(const QString& asked, const QString& document, const QString& folder) {
    const auto wrong = [](const QString& reason) { return WantedPath{{}, reason}; };
    QString file = QDir::fromNativeSeparators(asked.trimmed());
    // Windows signs in to a server that it is asked about, so look at the name only.
    if (const auto server = ServerBehind(file); !server.empty() && server != package::ServerOf(document.toStdString())) {
        return wrong(Tr("Files on other computers are only written by the person"));
    }
    if (!QDir::isAbsolutePath(file) || file.startsWith(QLatin1Char(':'))) {
        if (file.contains(QLatin1Char('/'))) {
            return wrong(Tr("Give the whole path of the file, or only its name"));
        }
        file = folder + QLatin1Char('/') + file;
    }
    const QString name = file.section(QLatin1Char('/'), -1);
    const auto isBad = [](QChar c) { return c < QLatin1Char(' ') || QStringLiteral("<>:\"|?*").contains(c); };
    if (name.isEmpty() || name.startsWith(QLatin1Char('.')) || std::any_of(name.begin(), name.end(), isBad)) {
        return wrong(Tr("'%1' cannot be the name of a file").arg(name));
    }
    file = QDir::cleanPath(file);
    if (const QString place = QFileInfo(file).absolutePath(); !QFileInfo(place).isDir()) {
        return wrong(Tr("There is no folder %1").arg(QDir::toNativeSeparators(place)));
    }
    return {file, {}};
}

QString WhyNotInVault([[maybe_unused]] const QString& file) {
#ifdef SPARK3D_HAS_PDM
    if (const auto tracked = services::pdm::Workspace::Find(ToPath(file)); tracked && !tracked->checkedOut) {
        return Tr("%1 belongs to a vault and is not checked out. Ask the person to check it out in the PDM tab, or choose another name")
            .arg(QFileInfo(file).fileName());
    }
#endif
    return {};
}

QString WhyNotReplace(const QString& file, const QJsonObject& input) {
    const QFileInfo info(file);
    if (info.isDir()) {
        return Tr("%1 is a folder").arg(QDir::toNativeSeparators(file));
    }
    if ((info.exists() || info.isSymLink()) && !input["replace"].toBool()) {
        return Tr("%1 is there already. Choose another name, or ask the person whether to replace it").arg(QDir::toNativeSeparators(file));
    }
    return WhyNotInVault(file);
}

} // namespace spark3d::ui::desktop
