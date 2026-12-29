#pragma once

#include <string>
#include <string_view>

namespace spark3d::package {

/// The SHA-256 checksum (FIPS 180-4) as 64 small hexadecimal digits.
[[nodiscard]] std::string Sha256(std::string_view data);

} // namespace spark3d::package
