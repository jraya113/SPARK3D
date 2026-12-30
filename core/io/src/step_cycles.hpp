#pragma once

#include <filesystem>

namespace spark3d::io {

/// Whether an oriented edge in a STEP file stands for itself, directly or through others. Open CASCADE follows such
/// edges until the stack is full while it reads the file, and that ends the program whatever is done around it.
[[nodiscard]] bool HasEndlessEdges(const std::filesystem::path& step);

/// Whether a STEP file gives one number to several entities, which the format forbids. References are then unclear, and
/// when another number is missing too, Open CASCADE searches past the end of its list and may never come to an end.
[[nodiscard]] bool HasRepeatedNumbers(const std::filesystem::path& step);

} // namespace spark3d::io
