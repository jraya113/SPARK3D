#pragma once

#include "spark3d/services/pdm/vault_types.hpp"

#include <cstdint>
#include <set>
#include <string>
#include <string_view>
#include <vector>

/// Looking for files in the whole vault by what they are, and not only by words.
namespace spark3d::services::pdm {

/// How a property has to be. The values are saved. Upper and lower case count the same. The last two compare numbers,
/// such as costs, and find nothing in other texts.
enum class Compare { Contains = 0, Is = 1, IsNot = 2, IsEmpty = 3, AtLeast = 4, AtMost = 5 };

struct PropertyCondition {
    std::string name;
    Compare compare = Compare::Contains;
    std::string value;

    bool operator==(const PropertyCondition&) const = default;
};

/// The type of files of other programs, which have no kTypeProperty
inline constexpr std::string_view kOtherType = "Other";

struct FileSearch {
    /// What somebody has to do with a file. The values are saved.
    enum class Person { ChangedIt = 0, HasIt = 1 }; // Last, and checked out now

    std::string name; // Empty while it is not saved
    std::string text; // Words that the name, the comment and so on have, in any order
    std::vector<PropertyCondition> conditions; // All of them
    std::set<State> states;                    // One of them. Empty for any
    std::string type;                          // Empty for any
    std::string person;                        // Empty for anyone
    Person role = Person::ChangedIt;
    int days = 0; // Changed since so many days. 0 for any time

    bool operator==(const FileSearch&) const = default;
    /// Whether it would find every file.
    [[nodiscard]] bool IsEmpty() const;
};

/// Without the words, which the vault itself looks for. `now` is in seconds since 1970.
[[nodiscard]] bool Matches(const FileSearch& search, const FileInfo& file, std::int64_t now);

/// For saving them. What cannot be read is left out.
[[nodiscard]] std::string ToText(const std::vector<FileSearch>& searches);
[[nodiscard]] std::vector<FileSearch> SearchesFrom(const std::string& text);

} // namespace spark3d::services::pdm
