#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <vector>

namespace spark3d::kernel {

/// What stays along the borders of a face while its control points move.
enum class BorderHold { Free, InPlace, Tangent, Curvature };

/// A net of control points over a face. Each one pulls the part of the face around it along, softly,
/// so the face moves less than the point.
struct PointNet {
    int across = 6; // Points in the first direction of the face, 4 to 24
    int along = 6;
    BorderHold borders = BorderHold::InPlace;
};

struct ControlPoint {
    int row = 0;    // In the second direction
    int column = 0; // In the first direction
    Vec3 at;        // On the face as it is before any point moves
    Vec3 normal;    // Of the face there, of length 1
    bool moves = true; // False for one that holds the border
};

struct ControlPoints {
    std::vector<ControlPoint> points; // Row by row
    bool closedAcross = false;        // The last point of a row is a neighbor of the first
    bool closedAlong = false;
};

struct PointMove {
    int row = 0;
    int column = 0;
    Vec3 offset;

    friend bool operator==(const PointMove& a, const PointMove& b) {
        return a.row == b.row && a.column == b.column && a.offset.x == b.offset.x && a.offset.y == b.offset.y && a.offset.z == b.offset.z;
    }
};

[[nodiscard]] Result<ControlPoints> ControlPointsOf(const Shape& body, int face, const PointNet& net);

/// Bends a face with its control points. Where no point moves, it stays exactly as it was. Holes and
/// trimmed borders go along. Faces beside it have to keep their common edges.
[[nodiscard]] Result<Shape> MoveControlPoints(const Shape& body, int face, const PointNet& net, const std::vector<PointMove>& moves);

} // namespace spark3d::kernel
