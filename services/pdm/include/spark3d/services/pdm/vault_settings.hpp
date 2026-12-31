#pragma once

#include <cstdint>
#include <optional>
#include <string>

/// What the administrator of a vault decides for everyone who uses it.
namespace spark3d::services::pdm {

/// How the vault makes part numbers. The signs "#" of the pattern stand for the digits, so "P-#####" makes P-00001.
struct NumberScheme {
    std::string pattern; // Empty: the vault gives no numbers
    std::int64_t next = 1;

    bool operator==(const NumberScheme&) const = default;
};
/// Why this cannot be a pattern, or nothing. An empty one is fine.
[[nodiscard]] std::optional<std::string> PatternProblem(const std::string& pattern);
/// A number with more digits than the pattern has signs gets longer.
[[nodiscard]] std::string NumberFor(const std::string& pattern, std::int64_t number);
/// Whether this pattern could have made the number.
[[nodiscard]] bool FitsPattern(const std::string& pattern, const std::string& number);

/// The files that a release makes.
struct ReleaseKinds {
    bool pdf = true;  // Of drawings
    bool dxf = true;  // Of drawings
    bool step = true; // Of parts and assemblies

    [[nodiscard]] bool Any() const { return pdf || dxf || step; }
    bool operator==(const ReleaseKinds&) const = default;
};

/// What a release needs.
struct ReviewRules {
    bool secondPerson = false; // Nobody approves a change of their own
    bool notesDone = false;    // No comment on the files is open

    bool operator==(const ReviewRules&) const = default;
};

struct VaultSettings {
    NumberScheme numbers;
    ReleaseKinds releases;
    ReviewRules reviews{};

    bool operator==(const VaultSettings&) const = default;
};

} // namespace spark3d::services::pdm
