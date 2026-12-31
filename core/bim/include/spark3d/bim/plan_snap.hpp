#pragma once

#include "spark3d/bim/part_form.hpp"

#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::bim {

/// What a place that was pointed at was moved to
enum class SnapKind {
    None,     // To round numbers only
    End,      // Of a wall, a beam, a duct or a pipe
    Crossing, // Of two lines or axes
    Corner,   // Of a part seen from above
    Middle,   // Of a line
    OnLine,   // Of a part or an axis
    Straight, // In a direction of 45 degrees or a multiple of it, or in line with another end
};

struct SnapPoint {
    Vec3 at{}; // At the height of the level
    SnapKind kind = SnapKind::None;
    std::vector<FlatLine> helpers; // Lines that show why it is there
};

/// Finds the places of a level that someone who draws in its plan most likely means.
class PlanSnap {
public:
    /// Leaves out the parts in `without`, such as those that are being moved.
    PlanSnap(const IfcDocument& building, std::string_view level, const std::set<std::string>& without = {});

    /// `reach`: how far away a place may be, in meters. `step`: other places are rounded to it. `from`: where the
    /// line starts that is being drawn.
    [[nodiscard]] SnapPoint Find(const Vec3& pointed, double reach, double step, const std::optional<Vec3>& from = std::nullopt) const;

    [[nodiscard]] double Height() const { return height_; }

private:
    [[nodiscard]] std::optional<SnapPoint> PlaceNear(const Vec3& pointed, double reach) const;
    [[nodiscard]] std::optional<Vec3> CrossingNear(const Vec3& pointed, double reach) const;
    [[nodiscard]] std::optional<SnapPoint> InLine(const Vec3& pointed, double reach, double step, const std::optional<Vec3>& from) const;
    [[nodiscard]] std::optional<SnapPoint> OnLine(const Vec3& pointed, double reach, double step) const;

    double height_ = 0.0;
    std::vector<FlatLine> lines_;
    std::vector<Vec3> ends_;
    std::vector<Vec3> corners_;
};

/// The place at this distance from `from`, in the direction of `to`. A length of 0 gives `to` itself.
[[nodiscard]] Vec3 AtLength(const Vec3& from, const Vec3& to, double length);

} // namespace spark3d::bim
