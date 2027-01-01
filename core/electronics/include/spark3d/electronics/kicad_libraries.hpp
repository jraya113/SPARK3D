#pragma once

#include "spark3d/kernel/kernel_adapter.hpp"

#include <cstddef>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::electronics {

enum class KicadLibraryKind { Symbols,
                              Footprints };

/// A library of KiCad: a .kicad_sym file or .kicad_symdir folder with symbols, or a .pretty folder with footprints.
struct KicadLibrary {
    std::string name; ///< As KiCad shows it. Symbols name their footprints with it.
    std::filesystem::path path;
};

/// The libraries in a folder and the folders below it, by name. Hidden folders are left out.
[[nodiscard]] std::vector<KicadLibrary> FindKicadLibraries(const std::filesystem::path& folder, KicadLibraryKind kind);

struct KicadLibraryPlaces {
    std::filesystem::path settings; ///< KiCad's folder for settings, see KicadSettingsFolder
    std::filesystem::path tables;   ///< Where SPARK3D keeps its own lists of libraries
    std::filesystem::path shipped;  ///< The libraries that come with SPARK3D, one folder for each maker. Can be empty.
    std::filesystem::path folder;   ///< The user's own libraries. Can be empty.
};

struct KicadLibraryReport {
    std::size_t symbols = 0; ///< Libraries of the user's folder that KiCad shows
    std::size_t footprints = 0;
    std::vector<std::string> taken; ///< Libraries of that folder that are left out, because another one has the name
};

/// Puts the libraries of both folders on KiCad's list, which it reads when it starts. KiCad gets one line, which names
/// a list of SPARK3D, so that all others stay as the user left them. Without libraries, that line goes away.
[[nodiscard]] kernel::Result<KicadLibraryReport> ListKicadLibraries(const KicadLibraryPlaces& places);

/// Where KiCad 10 keeps its settings. Empty when the system does not tell it.
[[nodiscard]] std::filesystem::path KicadSettingsFolder();

/// Whether this kicad-cli is from a version that can follow SPARK3D's list: the KiCad that comes with SPARK3D can. Any
/// other one counts when KiCad 10 has made its settings on this computer.
[[nodiscard]] bool HasLibraryLists(const std::filesystem::path& cli);

/// The libraries that come with SPARK3D, or nothing.
[[nodiscard]] std::filesystem::path ShippedKicadLibraries();

/// The folder with the user's own libraries, for KicadLibraryVariables. It holds for the whole program. Can be empty.
void SetKicadLibraryFolder(const std::filesystem::path& folder);

/// The variables that every program of KiCad needs to find the 3D models of the shipped libraries and of the user's
/// folder, in UTF-8. A variable that the user has set stays.
[[nodiscard]] std::vector<std::pair<std::string, std::string>> KicadLibraryVariables();

} // namespace spark3d::electronics
