#pragma once

#include "spark3d/addon/addon.h"
#include "spark3d/kernel/kernel_types.hpp"

#include <filesystem>
#include <memory>
#include <string>

namespace spark3d::services::plugins {

/// The shared library of an add-on, loaded into this process and started. It can do whatever the person can do, so
/// load only what the person has switched on. Not for several threads.
class AddonLibrary {
public:
    /// `host` has to live longer than the result.
    [[nodiscard]] static kernel::Result<std::shared_ptr<AddonLibrary>> Load(const std::filesystem::path& file, const Spark3dHost& host);
    /// Stops the add-on. The code stays in memory until the program ends, because something may still point at it.
    ~AddonLibrary();
    AddonLibrary(const AddonLibrary&) = delete;
    AddonLibrary& operator=(const AddonLibrary&) = delete;

    /// Returns why the command did not work, or an empty text.
    [[nodiscard]] std::string Run(const std::string& command, const std::string& values);
    void Changed(const char* what);

private:
    AddonLibrary() = default;

    Spark3dAddon addon_{};
};

} // namespace spark3d::services::plugins
