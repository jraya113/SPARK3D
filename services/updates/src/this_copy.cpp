#include "spark3d/services/updates/this_copy.hpp"

#include <QDir>
#include <QFileInfo>

namespace spark3d::services::updates {

std::optional<Version> OwnVersion() { return ReadVersion(SPARK3D_RELEASE); }

Kind KindOf(const QString& programFolder) {
#if defined(Q_OS_WIN)
    return QFileInfo::exists(programFolder + QStringLiteral("/Uninstall.exe")) ? Kind::WindowsSetup : Kind::WindowsFolder;
#elif defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
    return LinuxKindOf(programFolder, {{}, qEnvironmentVariable("APPIMAGE"), qEnvironmentVariable("APPDIR")});
#else
    Q_UNUSED(programFolder);
    return Kind::Other;
#endif
}

Kind LinuxKindOf(const QString& programFolder, const LinuxTraces& traces) {
    const QString place = programFolder + QLatin1Char('/');
    if (!traces.appFolder.isEmpty() && place.startsWith(traces.appFolder + QLatin1Char('/')) && QFileInfo(traces.appImage).isFile()) {
        return Kind::AppImage;
    }
    // Where the packages put it. The lists of the system tell it from a folder that someone made by hand.
    if (!place.startsWith(traces.root + QStringLiteral("/opt/spark-designer/"))) {
        return Kind::LinuxFolder;
    }
    if (QFileInfo::exists(traces.root + QStringLiteral("/var/lib/dpkg/info/spark-designer.list"))) {
        return Kind::DebPackage;
    }
    if (!QDir(traces.root + QStringLiteral("/var/lib/pacman/local")).entryList({QStringLiteral("spark-designer-[0-9]*")}, QDir::Dirs).isEmpty()) {
        return Kind::ArchPackage;
    }
    // The list of rpm is a database, so the command that only the package adds has to do.
    const bool hasRpm = QFileInfo::exists(traces.root + QStringLiteral("/usr/lib/sysimage/rpm")) || QFileInfo::exists(traces.root + QStringLiteral("/var/lib/rpm"));
    const bool hasCommand = QFileInfo(traces.root + QStringLiteral("/usr/bin/spark-designer")).isSymLink();
    return hasRpm && hasCommand ? Kind::RpmPackage : Kind::LinuxFolder;
}

bool IsSystemPackage(Kind kind) { return kind == Kind::DebPackage || kind == Kind::RpmPackage || kind == Kind::ArchPackage; }

QList<QStringList> InstallCommands(Kind kind, const QString& file) {
    const auto command = [&file](const char* words) { return QString::fromLatin1(words).split(QLatin1Char(' ')) << file; };
    switch (kind) {
    case Kind::DebPackage:
        return {command("apt-get install --yes")};
    case Kind::RpmPackage: // The packages have no signature of rpm. SPARK3D has checked its own one before.
        return {command("zypper --non-interactive install --allow-unsigned-rpm"), command("dnf install --assumeyes --nogpgcheck")};
    case Kind::ArchPackage:
        return {command("pacman -U --noconfirm")};
    default:
        return {};
    }
}

} // namespace spark3d::services::updates
