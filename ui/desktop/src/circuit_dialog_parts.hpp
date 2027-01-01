#pragma once

#include "circuit_dialog.hpp"

#include <QString>

#include <filesystem>
#include <string>

// What the files of CircuitDialog share.
namespace spark3d::ui::desktop {

inline QString Text(const std::string& text) {
    return QString::fromStdString(text);
}

inline constexpr auto kRenodeFolder = "electronics/renodeFolder"; // In the settings
inline constexpr auto kNodeFolder = "electronics/nodeFolder";

inline constexpr auto kPythonFolder = "electronics/pythonFolder";
inline constexpr auto kAllowedPrograms = "electronics/allowedPrograms";

/// A separate program that runs the programs of some chips.
struct SimulatorNames {
    const char* program;
    const char* row; // Names of the widgets
    const char* button;
    const char* folder; // In the settings
    std::filesystem::path (*find)(const std::filesystem::path&);
    bool (*isIn)(const std::filesystem::path&);
};

[[nodiscard]] const SimulatorNames& NamesOf(electronics::ChipSimulator simulator);

/// The folder that the user chose, or an empty path.
[[nodiscard]] std::filesystem::path SimulatorFolder(const char* key);

} // namespace spark3d::ui::desktop
