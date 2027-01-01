#pragma once

#include "spark3d/services/updates/release.hpp"

#include <QString>
#include <QStringList>

#include <optional>

namespace spark3d::services::updates {

/// The version that this program was released as. Nothing when somebody built it without the CMake variable
/// SPARK3D_RELEASE, because it can then have changes that no release has.
[[nodiscard]] std::optional<Version> OwnVersion();

/// How the program in this folder came onto the computer
[[nodiscard]] Kind KindOf(const QString& programFolder);

/// Where a program on Linux finds out about itself. A test has a folder of its own in place of the whole system.
struct LinuxTraces {
    QString root;      // Empty for the real system
    QString appImage;  // What the start program of an AppImage says: its file, and the folder that it opened it as.
    QString appFolder; // Programs inherit both from each other, so they may be about another one.
};
[[nodiscard]] Kind LinuxKindOf(const QString& programFolder, const LinuxTraces& traces);

/// Whether the system installs this kind, and asks for a password
[[nodiscard]] bool IsSystemPackage(Kind kind);

/// The commands that install a package, the best one first. Each begins with the name of its program.
[[nodiscard]] QList<QStringList> InstallCommands(Kind kind, const QString& file);

} // namespace spark3d::services::updates
