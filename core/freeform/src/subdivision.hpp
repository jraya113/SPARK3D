#pragma once

#include "spark3d/freeform/cage.hpp"

#include <cmath>
#include <map>
#include <vector>

namespace spark3d::freeform {

// Vector arithmetic that this module needs in every file.
[[nodiscard]] inline kernel::Vec3 Plus(const kernel::Vec3& a, const kernel::Vec3& b, double scale = 1.0) {
    return {a.x + scale * b.x, a.y + scale * b.y, a.z + scale * b.z};
}
[[nodiscard]] inline kernel::Vec3 Minus(const kernel::Vec3& a, const kernel::Vec3& b) { return Plus(a, b, -1.0); }
[[nodiscard]] inline kernel::Vec3 Times(double s, const kernel::Vec3& a) { return {s * a.x, s * a.y, s * a.z}; }
[[nodiscard]] inline double Dot(const kernel::Vec3& a, const kernel::Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
[[nodiscard]] inline kernel::Vec3 Cross(const kernel::Vec3& a, const kernel::Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

[[nodiscard]] inline double LengthOf(const kernel::Vec3& v) { return std::sqrt(Dot(v, v)); }
/// 0 for a vector without a length.
[[nodiscard]] inline kernel::Vec3 UnitOf(const kernel::Vec3& v) {
    const double length = LengthOf(v);
    return length > 1.0e-9 ? Times(1.0 / length, v) : kernel::Vec3{};
}

/// What touches what in a cage. The cage has to be valid.
class Net {
public:
    explicit Net(const Cage& cage);

    struct Edge {
        CageEdge points{};
        std::vector<int> faces; // One at a border, else two
        bool sharp = false;     // A crease or a border
    };

    [[nodiscard]] const std::vector<Edge>& Edges() const { return edges_; }
    [[nodiscard]] int EdgeIndex(int a, int b) const { return index_.at(EdgeOf(a, b)); }
    [[nodiscard]] const Edge& EdgeBetween(int a, int b) const { return edges_[static_cast<std::size_t>(EdgeIndex(a, b))]; }
    [[nodiscard]] const std::vector<int>& FacesAt(int point) const { return facesAt_[static_cast<std::size_t>(point)]; }
    [[nodiscard]] const std::vector<int>& EdgesAt(int point) const { return edgesAt_[static_cast<std::size_t>(point)]; }
    [[nodiscard]] int SharpCount(int point) const;

private:
    std::vector<Edge> edges_; // In the order of EdgesOf
    std::map<CageEdge, int> index_;
    std::vector<std::vector<int>> facesAt_;
    std::vector<std::vector<int>> edgesAt_;
};

/// How the surface behaves at a point of the cage.
enum class PointKind {
    Smooth,
    Crease, // A sharp edge runs through it
    Corner, // Three sharp edges meet, or a sheet ends there
};
[[nodiscard]] PointKind KindOf(const Net& net, int point);

/// One step of Catmull and Clark.
struct Subdivided {
    Cage cage; // Only faces with four points
    std::vector<int> faceOf; // The old face of each new one
    std::map<CageEdge, int> edgeOf; // The old edge of each new edge that lies on one
};
[[nodiscard]] Subdivided Subdivide(const Cage& cage);

/// One Bézier patch. p[i][j] runs with i from the first to the second point of its face, and with j
/// from the first to the fourth. Both go up to `degree`, which is 3 or 5.
struct Patch {
    int degree = 3;
    std::array<std::array<kernel::Vec3, 6>, 6> p{};
    /// The border from each corner to the next one, which always has degree 4.
    std::array<std::array<kernel::Vec3, 5>, 4> sides{};

    [[nodiscard]] const kernel::Vec3& Corner(std::size_t index) const { return sides[index][0]; }
};

/// The patches of the faces of a cage in which every face has four points. Neighbors share their
/// border points exactly. Away from points where not four faces meet, they are the surface of
/// Catmull and Clark itself, and near such points they come close to it (Loop and Schaefer, 2008). There, they
/// have the degree 5, so that the surface has no kink between two of them.
[[nodiscard]] std::vector<Patch> PatchesOf(const Cage& cage);

/// Where the surface is at each point of a cage.
[[nodiscard]] std::vector<kernel::Vec3> SurfaceAt(const Cage& cage);

/// Moves points of a cage until the surface goes through these places. Other points stay.
void PullThrough(Cage& cage, const std::map<int, kernel::Vec3>& places);

[[nodiscard]] kernel::Vec3 PointOn(const Patch& patch, double u, double v);

} // namespace spark3d::freeform
