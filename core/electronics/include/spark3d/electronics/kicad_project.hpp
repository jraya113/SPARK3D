#pragma once

#include "spark3d/kernel/kernel_adapter.hpp"

#include <filesystem>

namespace spark3d::electronics {

/// Makes a KiCad project with an empty schematic and a board that has only its outline, a rectangle of `size` in mm.
/// `project` ends in .kicad_pro, and its folder is made when it is missing. Never replaces a file.
[[nodiscard]] kernel::Result<bool> MakeKicadProject(const std::filesystem::path& project, const kernel::Vec2& size);

/// The project that a schematic or a board belongs to: the file of the same name beside it. A project is its own.
/// Empty when there is none.
[[nodiscard]] std::filesystem::path KicadProjectOf(const std::filesystem::path& file);

} // namespace spark3d::electronics
