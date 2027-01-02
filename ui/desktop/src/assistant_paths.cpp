#include "assistant_paths.hpp"

#include "document_address.hpp"
#include "file_path.hpp"
#include "settings.hpp"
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

const QString kFoldersSetting = QStringLiteral("assistantFolders");
const QString kReplaceSetting = QStringLiteral("assistantReplace");

#ifdef Q_OS_WIN
constexpr auto kCase = Qt::CaseInsensitive;
#else
constexpr auto kCase = Qt::CaseSensitive;
#endif

/// True when the folder `place`, whose links are followed already, is `folder` or lies in it.
bool IsIn(const QString& place, const QString& folder, bool withInner) {
    const QString allowed = QFileInfo(folder).canonicalFilePath();
    if (place.isEmpty() || allowed.isEmpty()) { // One of them does not exist.
        return false;
    }
    const QString start = allowed.endsWith(QLatin1Char('/')) ? allowed : allowed + QLatin1Char('/');
    return place.compare(allowed, kCase) == 0 || (withInner && place.startsWith(start, kCase));
}

/// A document that lies in one of these must not open everything inside.
bool IsWide(const QString& folder) {
    const QDir inside(QFileInfo(folder).canonicalFilePath());
    return inside.isRoot() || inside == QDir(QDir::home().canonicalPath());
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
    if (const auto tracked = services::pdm::Workspace::Find(ToPath(FileWith(file))); tracked && !tracked->checkedOut) {
        return Tr("%1 belongs to a vault and is not checked out. Ask the person to check it out in the Spark Vault tab, or choose another name")
            .arg(QFileInfo(file).fileName());
    }
#endif
    return {};
}

FileRules FileRules::Saved() {
    const auto settings = Settings();
    return {settings.value(kFoldersSetting).toStringList(), settings.value(kReplaceSetting, false).toBool()};
}

void FileRules::Save() const {
    auto settings = Settings();
    settings.setValue(kFoldersSetting, folders);
    settings.setValue(kReplaceSetting, mayReplace);
}

QString FileLimits::WhyNot(const QString& file, const QJsonObject& input, const QString& folder) const {
    const QFileInfo info(file);
    const QString shown = QDir::toNativeSeparators(file);
    const auto rules = FileRules::Saved();
    // Links are followed, so that none of them leads out of the folders.
    const QString place = QFileInfo(info.absolutePath()).canonicalFilePath();
    const bool isAllowed = IsIn(place, folder, !IsWide(folder)) ||
                           std::any_of(rules.folders.begin(), rules.folders.end(), [&](const QString& each) { return IsIn(place, each, true); });
    if (!isAllowed) {
        return Tr("The person does not allow writing in %1. Use a name without a folder to put the file beside the document, or ask them to add the folder in the AI Assistant window of Spark Designer")
            .arg(QDir::toNativeSeparators(info.absolutePath()));
    }
    if (info.isSymLink()) {
        return Tr("%1 is a link to another place. Choose another name").arg(shown);
    }
    if (info.isDir()) {
        return Tr("%1 is a folder").arg(shown);
    }
    if (info.exists()) {
        if (!input["replace"].toBool()) {
            return Tr("%1 is there already. Choose another name, or ask the person whether to replace it").arg(shown);
        }
        if (!IsMade(file) && !rules.mayReplace) {
            return Tr("%1 is there already, and the person does not allow replacing files that you did not make. Choose another name, or ask them to allow it in the AI Assistant window of Spark Designer")
                .arg(shown);
        }
    }
    return WhyNotInVault(file);
}

bool FileLimits::IsMade(const QString& file) const {
    const auto made = made_.constFind(QFileInfo(file).canonicalFilePath());
    return made != made_.constEnd() && *made == StampOf(file);
}

void FileLimits::Remember(const QString& file) {
    made_.insert(QFileInfo(file).canonicalFilePath(), StampOf(file));
}

FileLimits::Stamp FileLimits::StampOf(const QString& file) {
    const QFileInfo info(file);
    return {info.size(), info.lastModified()};
}

} // namespace spark3d::ui::desktop
