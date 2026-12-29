#pragma once

#include "spark3d/services/plugins/plugin.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace spark3d::services::plugins {

/// Reads a plugin from a folder with its files, or from a ZIP file that has them at its top.
[[nodiscard]] kernel::Result<Plugin> OpenPlugin(const std::filesystem::path& place);

/// The folder in which SPARK3D keeps its own copies of the plugins that the person added, each in a folder
/// with the ID as its name.
class PluginFolder {
public:
    explicit PluginFolder(std::filesystem::path folder) : folder_(std::move(folder)) {}

    struct Entry {
        std::string id;
        kernel::Result<Plugin> plugin; // Without success when somebody damaged it
    };
    /// In the order of their IDs.
    [[nodiscard]] std::vector<Entry> All() const;
    /// Writes a copy with only the files that the plugin names. One with the same ID is replaced.
    [[nodiscard]] kernel::Result<bool> Add(const Plugin& plugin) const;
    [[nodiscard]] kernel::Result<bool> Remove(const std::string& id) const;

private:
    std::filesystem::path folder_;
};

} // namespace spark3d::services::plugins
