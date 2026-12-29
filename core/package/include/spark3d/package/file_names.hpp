#pragma once

#include <array>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

// What the name of a file says about it. All files of SPARK3D have the same ending, and what is inside says whether it is
// a part, an assembly, a drawing or a presentation. Files of older versions have other endings and still open.
namespace spark3d::package {

inline constexpr std::string_view kEnding = ".SPARK";

// From 2026-12-25 on. A part had kEnding already.
inline constexpr std::string_view kFormerAssemblyEnding = ".SPARKS";
inline constexpr std::string_view kFormerDrawingEnding = ".SPARKD";
inline constexpr std::string_view kFormerPresentationEnding = ".SPARKP";

// Before that
inline constexpr std::string_view kOldModelEnding = ".spark3d"; // Parts and assemblies alike
inline constexpr std::string_view kOldDrawingEnding = ".spark3ddraw";
inline constexpr std::string_view kOldPresentationEnding = ".spark3dshow";

/// All endings of files that can be a part or an assembly.
inline constexpr std::array kModelEndings{kEnding, kFormerAssemblyEnding, kOldModelEnding};

enum class OwnFile { None, // Of another program
                     Part,
                     Assembly,
                     Model, // A part or an assembly
                     Drawing,
                     Presentation,
                     Any }; // The name has kEnding, so only the content says what it is

/// By the name alone, with or without its folder. Capital and small letters are the same.
[[nodiscard]] OwnFile OwnFileOf(std::string_view name);
/// Looks into the file as well. Still Any when there is no such file, or when it cannot be read.
[[nodiscard]] OwnFile OwnFileAt(const std::filesystem::path& file);

/// One of the endings that new files no longer get.
[[nodiscard]] bool HasOldEnding(std::string_view name);

/// The names that this file can have had before, such as "Pump.SPARKS" and "Pump.spark3d". None for files of others.
[[nodiscard]] std::vector<std::string> OldNamesOf(std::string_view name);

/// A name without its ending for a file that has to lie beside another one of the same name: "Pump Drawing"
[[nodiscard]] std::string NameWithKind(std::string_view name, OwnFile kind);

/// Android writes "Part1.SPARK (1)" when a name is taken and it does not know the ending. This gives
/// "Part1 (1).SPARK", so that the ending is last again. Other names stay as they are.
[[nodiscard]] std::string WithEndingLast(std::string_view name);

/// A part or an assembly, or a file that can be one.
[[nodiscard]] constexpr bool IsModel(OwnFile kind) {
    return kind == OwnFile::Part || kind == OwnFile::Assembly || kind == OwnFile::Model || kind == OwnFile::Any;
}

/// Whether a file of the kind `found` can be the one that somebody looks for as `wanted`.
[[nodiscard]] constexpr bool CanBe(OwnFile found, OwnFile wanted) {
    return found == wanted || found == OwnFile::Any || wanted == OwnFile::Any || (wanted == OwnFile::Model && IsModel(found)) ||
           (found == OwnFile::Model && IsModel(wanted));
}

/// The file itself when it exists. When its name has an old ending and only a file of the same name and kind with a
/// newer ending is there, that one: SPARK3D renames files when it opens them, and other files still ask for the
/// old name.
[[nodiscard]] std::filesystem::path PresentFile(const std::filesystem::path& file);

} // namespace spark3d::package
