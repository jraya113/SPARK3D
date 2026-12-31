#include "spark3d/services/updates/this_copy.hpp"

#include <QFileInfo>

namespace spark3d::services::updates {

std::optional<Version> OwnVersion() { return ReadVersion(SPARK3D_RELEASE); }

Kind KindOf(const QString& programFolder) {
#if defined(Q_OS_WIN)
    return QFileInfo::exists(programFolder + QStringLiteral("/Uninstall.exe")) ? Kind::WindowsSetup : Kind::WindowsFolder;
#elif defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
    // Where the package puts it. The list of dpkg tells it from a folder that someone made by hand.
    const bool isPackage = programFolder.startsWith(QStringLiteral("/opt/spark3d/")) && QFileInfo::exists(QStringLiteral("/var/lib/dpkg/info/spark3d.list"));
    return isPackage ? Kind::LinuxPackage : Kind::LinuxFolder;
#else
    Q_UNUSED(programFolder);
    return Kind::Other;
#endif
}

} // namespace spark3d::services::updates
