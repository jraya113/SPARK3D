#pragma once

#include "polygon.hpp"
#include "spark3d/bim/bim_types.hpp"

#include <array>
#include <optional>
#include <vector>

namespace spark3d::bim {

/// A straight line on the ground with its length
struct PlanLine {
    Point2 start{};
    Point2 way{}; // One meter along it
    double length = 0.0;

    [[nodiscard]] double Along(const Point2& p) const { return (p.x - start.x) * way.x + (p.y - start.y) * way.y; }
    /// Positive on the left
    [[nodiscard]] double Beside(const Point2& p) const { return (p.y - start.y) * way.x - (p.x - start.x) * way.y; }
    [[nodiscard]] Point2 At(double along, double beside) const {
        return {start.x + way.x * along - way.y * beside, start.y + way.y * along + way.x * beside};
    }
};

/// The line of a run seen from above. Nothing when it is upright, or no run.
[[nodiscard]] std::optional<PlanLine> PlanLineOf(const PartForm& form);
/// True when the run neither rises nor falls
[[nodiscard]] bool IsLevel(const PartForm& form);

/// Walls, doors and windows stand on their line. Beams, ducts and pipes have it in their middle.
[[nodiscard]] bool StandsOnLine(IfcElementType type) noexcept;

/// The area under a level run without joints
[[nodiscard]] std::vector<Vec3> StraightFootprint(const PartForm& form);

/// The bottom of an upright part
[[nodiscard]] double BottomOf(IfcElementType type, const PartForm& form);

/// A hole through a wall
struct WallHole {
    double from = 0.0; // Along the line of the wall
    double to = 0.0;
    double bottom = 0.0; // A height, as those of the wall
    double top = 0.0;
};

/// What a part has that its form does not say
struct WallCuts {
    std::vector<WallHole> holes;
    /// Its upper edge under a roof: how far along its line (x), and the height there (y). Empty when it goes straight up.
    std::vector<Point2> top;
    /// Ducts and pipes: how much shorter they are at their start and their end, where a bend or a branch begins
    std::array<double, 2> trims{};
};

/// Gives the element the bounds and the shape that go with its form and its footprint. A box gets no shape of its own.
/// An element that is right already stays as it is.
void ApplyForm(IfcElement& element, const WallCuts& cuts);

} // namespace spark3d::bim
