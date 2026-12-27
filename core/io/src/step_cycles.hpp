#pragma once

#include <filesystem>

namespace spark3d::io {

/// Whether an oriented edge in a STEP file stands for itself, directly or through others. Open CASCADE follows such
/// edges until the stack is full while it reads the file, and that ends the program whatever is done around it.
[[nodiscard]] bool HasEndlessEdges(const std::filesystem::path& step);

} // namespace spark3d::io
