#pragma once

#include <array>
#include <compare>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::services::updates {

/// A version of SemVer 2.0, such as 0.9.0 or 0.9.0-review.2, which comes before it.
struct Version {
    std::array<unsigned long long, 3> number{};
    std::vector<std::string> review; // What stands behind the "-", cut at each "."

    [[nodiscard]] bool IsReview() const { return !review.empty(); }
    [[nodiscard]] std::string Text() const;

    [[nodiscard]] std::strong_ordering operator<=>(const Version& other) const;
    [[nodiscard]] bool operator==(const Version& other) const = default;
};

/// With or without a "v" in front. Nothing for all that is not such a version.
[[nodiscard]] std::optional<Version> ReadVersion(std::string_view text);

} // namespace spark3d::services::updates
