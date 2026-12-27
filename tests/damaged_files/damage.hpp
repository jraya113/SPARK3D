#pragma once

#include <cstdint>
#include <string>

namespace spark3d::tests {

/// Changes a file in one to four places, as a bad download or a program with an error would. The same
/// number always gives the same damage, on every computer.
[[nodiscard]] std::string Damage(std::string bytes, std::uint64_t number);

} // namespace spark3d::tests
