#pragma once

#include "box_tree.hpp"
#include "spark3d/bim/ifc_document.hpp"

#include <vector>

namespace spark3d::bim {

/// Looks along lines through walls, floors, roofs, doors and windows.
class PartRays {
public:
    /// Rooms, ducts, furniture and other things that stand in the building are left out.
    explicit PartRays(const IfcDocument& building);

    struct Crossing {
        std::size_t part = 0; // Its place in the building
        double from = 0.0;    // Meters along the line
        double to = 0.0;
        double slant = 1.0; // How often the area across the line fits into the face that it meets
    };
    /// In their order. Where a door or a window is, its wall does not count.
    [[nodiscard]] std::vector<Crossing> Along(const Vec3& start, const Vec3& way, double length) const;

private:
    struct Body {
        std::size_t part = 0;
        Aabb3 box{};
        ElementMesh mesh;
        BoxTree triangles;
        std::size_t host = 0;     // The wall of an opening, or the part itself
        std::vector<Aabb3> holes; // Of walls that are plain boxes. All others have the holes in their mesh.
    };
    std::vector<Body> bodies_;
    BoxTree tree_;
};

/// The floor of a room, and whether a place is in it
class RoomSpace {
public:
    explicit RoomSpace(const IfcElement& room);
    [[nodiscard]] bool Has(const Vec3& p) const;
    [[nodiscard]] bool HasBelow(double x, double y) const; // Seen from above
    [[nodiscard]] const std::vector<std::vector<Vec3>>& Edges() const { return edges_; } // The outer one first
    [[nodiscard]] double Area() const;
    [[nodiscard]] double Bottom() const { return bottom_; }
    [[nodiscard]] double Top() const { return top_; }

private:
    std::vector<std::vector<Vec3>> edges_;
    double bottom_ = 0.0;
    double top_ = 0.0;
};

} // namespace spark3d::bim
