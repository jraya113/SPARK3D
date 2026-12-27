#pragma once

#include <array>
#include <filesystem>
#include <string>
#include <string_view>

// What the ending of a file's name says about it. Files get the first group of endings. Those of the
// second group come from versions before 2026-12-25 and still open.
namespace spark3d::package {

inline constexpr std::string_view kPartEnding = ".SPARK";
inline constexpr std::string_view kAssemblyEnding = ".SPARKS";
inline constexpr std::string_view kDrawingEnding = ".SPARKD";
inline constexpr std::string_view kPresentationEnding = ".SPARKP";

inline constexpr std::string_view kOldModelEnding = ".spark3d"; // Parts and assemblies alike
inline constexpr std::string_view kOldDrawingEnding = ".spark3ddraw";
inline constexpr std::string_view kOldPresentationEnding = ".spark3dshow";

/// All endings of parts and assemblies.
inline constexpr std::array kModelEndings{kPartEnding, kAssemblyEnding, kOldModelEnding};

enum class OwnFile { None, // Of another program
                     Part,
                     Assembly,
                     Model, // An old ending, so only the content says whether it is a part or an assembly
                     Drawing,
                     Presentation };

/// By the name alone, with or without its folder. Capital and small letters are the same.
[[nodiscard]] OwnFile OwnFileOf(std::string_view name);
[[nodiscard]] OwnFile OwnFileAt(const std::filesystem::path& file);

/// One of the endings that new files no longer get.
[[nodiscard]] bool HasOldEnding(std::string_view name);

/// The name that a part, an assembly, a drawing or a presentation had before the endings changed. Empty for others.
[[nodiscard]] std::string OldNameOf(std::string_view name);

/// Android writes "Part1.SPARK (1)" when a name is taken and it does not know the ending. This gives
/// "Part1 (1).SPARK", so that the ending is last again. Other names stay as they are.
[[nodiscard]] std::string WithEndingLast(std::string_view name);

/// A part or an assembly.
[[nodiscard]] constexpr bool IsModel(OwnFile kind) {
    return kind == OwnFile::Part || kind == OwnFile::Assembly || kind == OwnFile::Model;
}

/// The file itself when it exists. When its name has an old ending and only a file of the same name with a
/// new ending is there, that one: SPARK3D renames files when it opens them, and other files still ask for the
/// old name.
[[nodiscard]] std::filesystem::path PresentFile(const std::filesystem::path& file);

} // namespace spark3d::package
