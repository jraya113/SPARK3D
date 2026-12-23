#pragma once

#include <string>
#include <string_view>

// Files name other files, such as the parts of an assembly. The names come from whoever made the file.
namespace spark3d::package {

/// The computer that Windows asks for this file, such as "server" for "\\Server\folder\part.step".
/// "?" for a device or another special name, which no file of SPARK3D needs. Empty for all other
/// names. Windows signs in to such a computer by itself, so ask before a file from someone else
/// makes it do that. The answer is the same on every system.
[[nodiscard]] std::string ServerOf(std::string_view file);

} // namespace spark3d::package
