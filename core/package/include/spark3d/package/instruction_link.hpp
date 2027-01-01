#pragma once

#include "spark3d/package/file_links.hpp"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

// Work instructions are files of the program Instructor. Each can name the model file that it was made from.
namespace spark3d::package {

inline constexpr std::string_view kInstructionEnding = ".winst";

/// By the name alone. Capital and small letters are the same.
[[nodiscard]] bool IsInstruction(std::string_view name);
[[nodiscard]] bool IsInstructionAt(const std::filesystem::path& file);

struct InstructionLink {
    std::string path;   // Relative to the folder of the instruction, with "/"
    std::string sha256; // Of the model file when the instruction was made from it. Empty when it is not known
};
/// Nothing when the instruction names no model, when it cannot be read, or when the link is no relative path to a kind of
/// file that Instructor reads. An instruction works without its model, so none of this is an error.
[[nodiscard]] std::optional<InstructionLink> InstructionLinkIn(const std::filesystem::path& file);

/// Changes only the path of the model. Writes nothing when it stays. Gives what went wrong, or nothing.
/// ChangeFileLinks does this too for such a file.
[[nodiscard]] std::string ChangeInstructionLink(const std::filesystem::path& file, const NewLink& change);

} // namespace spark3d::package
