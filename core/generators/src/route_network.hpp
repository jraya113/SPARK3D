#pragma once

#include "spark3d/generators/routes.hpp"
#include "spark3d/kernel/kernel_types.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <vector>

// The lines of a route, how they hang together and how they bend. Private to core/generators.
namespace spark3d::generators::route {

using kernel::Vec3;

inline constexpr double kSame = 1.0e-4; // Points this close, in mm, are one

inline Vec3 Add(const Vec3& a, const Vec3& b, double s = 1.0) {
    return {a.x + s * b.x, a.y + s * b.y, a.z + s * b.z};
}
inline Vec3 Minus(const Vec3& a, const Vec3& b) {
    return Add(a, b, -1.0);
}
inline double Dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
inline Vec3 Cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline double Norm(const Vec3& v) {
    return std::sqrt(Dot(v, v));
}
inline Vec3 Unit(const Vec3& v) {
    const double n = Norm(v);
    return n > 1.0e-12 ? Vec3{v.x / n, v.y / n, v.z / n} : Vec3{};
}
inline double AngleBetween(const Vec3& a, const Vec3& b) {
    return std::atan2(Norm(Cross(a, b)), Dot(a, b));
}
inline Vec3 AnyAcross(const Vec3& d) {
    return Unit(Cross(std::abs(d.z) < 0.9 ? Vec3{0, 0, 1} : Vec3{1, 0, 0}, d));
}

/// A straight piece of a route, or a bend.
struct Piece {
    bool bend = false;
    Vec3 from{};
    Vec3 to{};
    Vec3 center{}; // Bends only
    Vec3 axis{};
    double angle = 0.0; // In radians
    double length = 0.0;
};

/// The way that a line has at a point on it.
Vec3 DirectionAt(const FrameLine& line, const Vec3& at);
double ArcAngle(const FrameLine& line);

/// One end of one line.
struct End {
    std::size_t line = 0;
    int end = 0;
};

struct Network {
    std::vector<FrameLine> lines;
    std::vector<Vec3> nodes;
    std::vector<std::array<std::size_t, 2>> nodesOf; // By line
    std::vector<std::vector<End>> at;                // By node

    /// Out of the node, along the line.
    [[nodiscard]] Vec3 Leaving(const End& e) const;
};

Network Connect(const std::vector<FrameLine>& input);

/// Lines that follow each other, each in the direction of the run.
struct Run {
    std::vector<FrameLine> lines;
    std::size_t first = 0; // Its nodes at both ends
    std::size_t last = 0;
    bool closed = false;
};

/// Which line continues each line past a node: the straightest pair at a branch when `through` is
/// set, otherwise only at nodes of two lines.
std::vector<Run> Runs(const Network& net, bool through);

/// The straight parts and bends of a run.
kernel::Result<std::vector<Piece>> PiecesOf(Run run, double bendRadius);
TubeFacts FactsOf(const std::vector<Piece>& pieces);

/// A round bar along the piece, or a pipe when `inner` is more than 0.
kernel::Result<kernel::Shape> Sweep(const Piece& piece, double outer, double inner);

} // namespace spark3d::generators::route
