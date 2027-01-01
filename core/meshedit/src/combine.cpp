#include "topology.hpp"
#include "vectors.hpp"

#include "spark3d/meshedit/distance_field.hpp"
#include "spark3d/meshedit/mesh_edit.hpp"

#ifdef SPARK3D_HAS_MANIFOLD
#include "solids.hpp"
#endif

#include <algorithm>
#include <array>
#include <unordered_map>

namespace spark3d::meshedit {
namespace {

using Out = Result<Triangles>;

/// The part of the triangles below the plane, without a cover.
Triangles Clip(const Triangles& mesh, const Plane3& plane) {
    const Vec3 normal = Unit(plane.normal);
    const double close = SizeOf(mesh) * 1.0e-9;
    std::vector<double> height;
    height.reserve(mesh.points.size());
    for (const auto& p : mesh.points) {
        const double h = Dot(p - plane.origin, normal);
        height.push_back(std::abs(h) <= close ? 0.0 : h);
    }
    Triangles out;
    out.points = mesh.points;
    std::unordered_map<std::uint64_t, std::uint32_t> cuts;
    const auto cut = [&](std::uint32_t a, std::uint32_t b) {
        const auto [entry, fresh] = cuts.try_emplace(EdgeKey(a, b), static_cast<std::uint32_t>(out.points.size()));
        if (fresh) {
            // From the lower corner, so that both triangles of an edge get the same place.
            const auto low = std::min(a, b), high = std::max(a, b);
            const double t = height[low] / (height[low] - height[high]);
            out.points.push_back(mesh.points[low] + (mesh.points[high] - mesh.points[low]) * t);
        }
        return entry->second;
    };
    for (const auto& c : mesh.corners) {
        const int above = (height[c[0]] > 0.0) + (height[c[1]] > 0.0) + (height[c[2]] > 0.0);
        const int below = (height[c[0]] < 0.0) + (height[c[1]] < 0.0) + (height[c[2]] < 0.0);
        if (above == 0) {
            out.corners.push_back(c);
            continue;
        }
        if (below == 0) {
            continue;
        }
        std::array<std::uint32_t, 4> outline{};
        std::size_t count = 0;
        for (std::size_t i = 0; i < 3; ++i) {
            const auto a = c[i], b = c[(i + 1) % 3];
            if (height[a] <= 0.0) {
                outline[count++] = a;
            }
            if (height[a] * height[b] < 0.0) {
                outline[count++] = cut(a, b);
            }
        }
        for (std::size_t i = 2; i < count; ++i) {
            out.corners.push_back({outline[0], outline[i - 1], outline[i]});
        }
    }
    return WithoutLoosePoints(out);
}

#ifndef SPARK3D_HAS_MANIFOLD
Out NotHere() {
    return Out::Failure("This version of Spark Designer cannot do this. Use the desktop version");
}
#endif

} // namespace

bool HasMeshBooleans() {
#ifdef SPARK3D_HAS_MANIFOLD
    return true;
#else
    return false;
#endif
}

#ifdef SPARK3D_HAS_MANIFOLD

Out CombineMeshes(const Triangles& a, const Triangles& b, kernel::BooleanOp op) {
    const auto first = ToManifold(a), second = ToManifold(b);
    if (!first || !second) {
        return Out::Failure(!first ? "The first mesh cannot be used. " + first.error
                                   : "The second mesh cannot be used. " + second.error);
    }
    const auto kind = op == kernel::BooleanOp::Fuse  ? manifold::OpType::Add
                      : op == kernel::BooleanOp::Cut ? manifold::OpType::Subtract
                                                     : manifold::OpType::Intersect;
    return FromManifold(first.value.Boolean(second.value, kind), "Nothing is left of the mesh");
}

Out ShellMesh(const Triangles& mesh, double thickness, ShellSide side, double detail) {
    const auto solid = ToManifold(mesh);
    if (!solid) {
        return Out::Failure(solid.error);
    }
    const double size = SizeOf(mesh);
    if (!(thickness > 0.0) || thickness > size) {
        return Out::Failure("Enter a thickness that fits the mesh");
    }
    const double length = detail > 0.0 ? detail : std::clamp(thickness * 0.5, size / 150.0, size / 40.0);
    const bool inside = side == ShellSide::Inside;
    const auto wall = LevelOf(DistanceField(mesh), length, inside ? thickness : -thickness);
    if (!wall) {
        return Out::Failure(wall.error);
    }
    if (wall.value.IsEmpty()) {
        return Out::Failure("The mesh is too thin for this wall. Enter a smaller thickness");
    }
    return FromManifold(inside ? solid.value - wall.value : wall.value - solid.value, "Nothing is left of the mesh");
}

Out RebuildMesh(const Triangles& mesh, double detail) {
    const auto ready = Ready(mesh);
    if (!ready) {
        return ready;
    }
    const double size = SizeOf(ready.value);
    const auto solid = LevelOf(DistanceField(ready.value), detail > 0.0 ? detail : size / 120.0, 0.0);
    if (!solid) {
        return Out::Failure(solid.error);
    }
    return FromManifold(solid.value, "The mesh encloses no space");
}

#else

Out CombineMeshes(const Triangles&, const Triangles&, kernel::BooleanOp) {
    return NotHere();
}
Out ShellMesh(const Triangles&, double, ShellSide, double) {
    return NotHere();
}
Out RebuildMesh(const Triangles&, double) {
    return NotHere();
}

#endif

Out CutMesh(const Triangles& mesh, const Plane3& plane, bool close) {
    const auto ready = Ready(mesh);
    if (!ready) {
        return ready;
    }
    if (!(Length(plane.normal) > 0.0)) {
        return Out::Failure("Select a plane");
    }
    auto cut = Clip(ready.value, plane);
    if (cut.corners.empty()) {
        return Out::Failure("The whole mesh is on the side that is cut off");
    }
    if (cut.corners.size() == ready.value.corners.size() && cut.points.size() == ready.value.points.size()) {
        return Out::Failure("The plane does not cross the mesh");
    }
    if (!close) {
        return Out::Success(std::move(cut));
    }
#ifdef SPARK3D_HAS_MANIFOLD
    const auto solid = ToManifold(ready.value);
    if (!solid) {
        return Out::Failure(solid.error + ", or leave the cut open");
    }
    const Vec3 normal = Unit(plane.normal) * -1.0;
    return FromManifold(solid.value.TrimByPlane({normal.x, normal.y, normal.z}, Dot(normal, plane.origin)),
                        "The whole mesh is on the side that is cut off");
#else
    return NotHere();
#endif
}

} // namespace spark3d::meshedit
