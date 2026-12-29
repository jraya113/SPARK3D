#pragma once

#include "spark3d/document/sketch_data.hpp"

#include <vector>

namespace spark3d::sketch {

enum class ProfileIssueKind {
    Gap,         // An end that almost meets another end, or almost lies on a curve
    OpenEnd,     // An end with nothing near it
    Overlap,     // Two curves that lie on each other, wholly or in part
    Crossing,    // Two curves that cross between their ends
    SelfCrossing // A curve that crosses itself
};

/// Something in a profile that may keep it from becoming a solid. Crossings may be intended.
struct ProfileIssue {
    ProfileIssueKind kind = ProfileIssueKind::OpenEnd;
    kernel::Vec2 at{};
    kernel::Vec2 to{};       // Of a gap: its other side
    std::vector<int> curves; // One or two
    /// Of a gap that can be closed: the end, and the other end or 0 when it goes onto the second curve
    int end = 0;
    int otherEnd = 0;

    [[nodiscard]] bool CanClose() const { return kind == ProfileIssueKind::Gap && end != 0; }
};

/// Looks at every curve that is not a construction line. Ends up to `largestGap` apart count as a gap.
/// The gaps come first, and the crossings last.
[[nodiscard]] std::vector<ProfileIssue> CheckProfile(const document::SketchData& sketch, double largestGap);

struct ClosedGaps {
    document::SketchData sketch;
    int closed = 0;
    int left = 0;       // Gaps that the constraints hold open
    double moved = 0.0; // The most that a point has moved
};

/// Joins the ends at every gap with a constraint. What would move a point further than `largestGap`
/// is left as it is.
[[nodiscard]] ClosedGaps CloseGaps(const document::SketchData& sketch, double largestGap);

} // namespace spark3d::sketch
