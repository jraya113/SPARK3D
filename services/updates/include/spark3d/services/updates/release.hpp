#pragma once

#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/services/updates/version.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace spark3d::services::updates {

/// Which versions someone wants to hear of
enum class Channel { Stable,
                     Review }; // The review versions too

struct Package {
    std::string name;
    std::string url;
    long long size = 0;
};

struct Release {
    Version version;
    std::string tag;
    std::string notes; // Markdown
    std::string page;  // Where a person can read about it and download it
    std::vector<Package> packages;

    [[nodiscard]] const Package* Find(std::string_view name) const;
};

/// How this copy of SPARK3D came onto the computer, which says what can replace it
enum class Kind { WindowsSetup,
                  WindowsFolder,
                  DebPackage,  // Debian and Ubuntu
                  RpmPackage,  // Fedora, openSUSE and Red Hat
                  ArchPackage, // Arch and its relatives
                  AppImage,    // One file that nobody installs
                  LinuxFolder,
                  Other };

[[nodiscard]] std::string PackageName(Kind kind, std::string_view tag);

/// Reads GitHub's list of releases. Leaves out drafts, those with another kind of name, and addresses outside of GitHub.
[[nodiscard]] kernel::Result<std::vector<Release>> ReadReleases(std::string_view json);

/// The newest one that is newer than `current`, or null
[[nodiscard]] const Release* NewerThan(const Version& current, const std::vector<Release>& releases, Channel channel);

} // namespace spark3d::services::updates
