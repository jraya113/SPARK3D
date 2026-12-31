#pragma once

#include "spark3d/services/pdm/vault_types.hpp"

#include <cstdint>
#include <string>

namespace spark3d::services::pdm {

/// What someone wrote about a version of a file, for everyone who uses the vault. It stays, also when it is done.
struct Note {
    Id id = 0;
    Id file = 0;
    std::string path;
    int version = 0;
    std::string author;
    std::int64_t time = 0;
    std::string text;
    std::string marks;  // What was drawn on the picture of the version, as JSON of the program that drew it
    std::string doneBy; // Empty while it is open
    std::int64_t doneAt = 0;
};
inline constexpr std::size_t kLongestNote = 4000;     // Bytes
inline constexpr std::size_t kLargestMarks = 200'000; // Bytes

/// Something in the vault that goes on only when this user does something.
struct Task {
    /// The values are sent to programs.
    enum class Kind {
        ApproveOrder = 0,
        ReleaseOrder = 1,
        ReworkOrder = 2, // It came back from the review
        ApproveFile = 3,
        AnswerNote = 4
    };
    Kind kind = Kind::ApproveOrder;
    Id order = 0;     // Or 0
    Id file = 0;      // Or 0
    std::string name; // The title of the order, or the path of the file
    std::string by;   // Who waits
    std::int64_t since = 0;
    std::string text; // The comment, or why the order came back

    bool operator==(const Task&) const = default;
};

} // namespace spark3d::services::pdm
