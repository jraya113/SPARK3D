#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/document/length_unit.hpp"
#include "spark3d/kernel/compare.hpp"

#include <functional>
#include <string>
#include <vector>

namespace spark3d::document {

/// What became of one body.
struct BodyChange {
    enum class Kind { Same,
                      Changed,
                      Added,     // Only in the newer version
                      Removed,   // Only in the older one
                      Unknown }; // Could not be compared, see `error`
    Kind kind = Kind::Same;
    std::string body;  // In the newer version, or for a removed one in the older
    std::string name;
    kernel::ShapeDifference difference{}; // `missing` was taken away and `extra` was added
    std::string error{};
};

/// A value or a feature that is not the same any more.
struct ValueChange {
    std::string what;   // The parameter or the feature, by name
    std::string value;  // Of the feature, such as "distance", or empty for a parameter or a whole feature
    std::string before; // Empty for something new
    std::string after;  // Empty for something that is gone
    bool isFeature = false; // A whole feature came or went, and before or after is its type
};

struct VersionChanges {
    std::vector<BodyChange> bodies;
    std::vector<ValueChange> values; // Only what both documents have a history for
    double added = 0.0;              // mm^3
    double removed = 0.0;
    [[nodiscard]] bool IsSame() const;
};

/// Compares two versions where they are. Bodies belong together by their ID, their name or their place.
/// `unit` is the one that the lengths in `values` are written in. `goesOn` is asked before each body, and stops the work
/// with false. The result is then of no use.
[[nodiscard]] VersionChanges CompareVersions(const ICommandSession& older, const ICommandSession& newer, LengthUnit unit = LengthUnit::Millimeter,
                                             const std::function<bool()>& goesOn = {});

} // namespace spark3d::document
