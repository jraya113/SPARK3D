#pragma once

#include "spark3d/services/pdm/vault_types.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

/// What the administrator of a vault decides for everyone who uses it.
namespace spark3d::services::pdm {

/// How the vault makes part numbers. The signs "#" of the pattern stand for the digits, so "P-#####" makes P-00001.
struct NumberScheme {
    std::string pattern; // Empty: the vault gives no numbers
    std::int64_t next = 1;

    bool operator==(const NumberScheme&) const = default;
};
/// Another pattern, for some files only.
struct NumberRule {
    NumberScheme numbers;
    std::string type; // kPartType or kAssemblyType, or empty for both
    Id folder = 0;    // With all folders in it. 0 for the whole vault

    bool operator==(const NumberRule&) const = default;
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

/// A state with a name of the vault, such as "Waiting for a Quote". What may be done with a file in it is up to `state`.
struct Stage {
    std::string name;
    State state = State::InWork;
    Role role = Role::Editor; // Who may set it, at least

    bool operator==(const Stage&) const = default;
};

struct VaultSettings {
    NumberScheme numbers;
    ReleaseKinds releases;
    ReviewRules reviews{};
    std::vector<NumberRule> numberRules{}; // The first one that fits a file counts, before `numbers`.
    std::vector<Stage> stages{};
    std::string maker{};  // The user whose computer makes the files of all releases. Empty: the one that releases
    bool browser = false; // Users may open the vault in a web browser. Only a server can do this

    bool operator==(const VaultSettings&) const = default;
};
/// Why a vault cannot have these settings, or nothing.
[[nodiscard]] std::optional<std::string> SettingsProblem(const VaultSettings& settings);

} // namespace spark3d::services::pdm
