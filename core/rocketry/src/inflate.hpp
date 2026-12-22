#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace spark3d::rocketry {

/// Unpacks data that is compressed as RFC 1951 describes ("deflate"), as in zip and gzip files.
/// Nothing when the data is damaged or unpacks to more than `most` bytes.
[[nodiscard]] std::optional<std::string> Inflate(std::string_view packed, std::size_t most);

} // namespace spark3d::rocketry
