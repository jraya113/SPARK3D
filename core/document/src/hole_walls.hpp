// The round holes of bodies, as screws need them: their walls, and the flat faces around their ends.
#pragma once

#include "feature_support.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace spark3d::document::hole_walls {

inline constexpr double kOffAxis = 0.1; // Holes that are further apart are not one
inline constexpr double kStraight = 1.0e-4;

/// The wall of a round hole in one body.
struct Wall {
    std::size_t body = 0;
    std::string face;
    int index = -1;
    kernel::Vec3 origin{}; // In the middle of its length
    kernel::Vec3 way{};
    double radius = 0.0;
    double length = 0.0;
};

/// Where the head of a screw goes.
struct HeadSeat {
    std::string face; // Flat, under the head, or at the rim of a countersink
    double rim = 0.0; // The largest radius around the hole on that face
};

/// A body with what the search for holes needs of it.
struct Body {
    std::string id;
    kernel::Shape shape;
    std::vector<FaceRef> faces;
    kernel::BoundingBox bounds{};
};

/// The flat face around one end of a hole, also behind a chamfer, a rounded rim or a countersink.
[[nodiscard]] std::optional<HeadSeat> SeatAt(const Body& body, const Wall& wall, const kernel::Vec3& up);

/// The walls of all holes that a screw could go through.
[[nodiscard]] std::vector<Wall> WallsOf(const std::vector<Body>& bodies);

/// True when one of the bodies lies in the middle of the hole at `at`, such as a screw.
[[nodiscard]] bool IsOccupied(const std::vector<Body>& all, const kernel::Vec3& at, const kernel::Vec3& way, double from, double to, double radius);

struct Span {
    double from = 0.0;
    double to = 0.0;
};
/// The depths between which a body has material around the screw, one span for each of its walls. The
/// screw starts at the origin of `way` and goes along it.
[[nodiscard]] std::vector<Span> SpansUnder(const kernel::Shape& body, const kernel::Axis3& way, double diameter);

} // namespace spark3d::document::hole_walls
