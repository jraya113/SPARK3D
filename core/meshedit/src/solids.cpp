#include "solids.hpp"

#include "topology.hpp"
#include "vectors.hpp"

#include <algorithm>
#include <limits>
#include <vector>

namespace spark3d::meshedit {
namespace {

constexpr double kMaxCells = 6.0e6; // About ten seconds on one core

} // namespace

Result<manifold::Manifold> ToManifold(const Triangles& mesh) {
    using Out = Result<manifold::Manifold>;
    const auto ready = Ready(mesh);
    if (!ready) {
        return Out::Failure(ready.error);
    }
    const auto check = CheckMesh(ready.value);
    if (!check.Closed()) {
        return Out::Failure("The mesh is not closed. Repair it first");
    }
    manifold::MeshGL64 data;
    data.numProp = 3;
    data.vertProperties.reserve(ready.value.points.size() * 3);
    for (const auto& p : ready.value.points) {
        data.vertProperties.insert(data.vertProperties.end(), {p.x, p.y, p.z});
    }
    data.triVerts.reserve(ready.value.corners.size() * 3);
    for (const auto& c : ready.value.corners) {
        data.triVerts.insert(data.triVerts.end(), {c[0], c[1], c[2]});
    }
    manifold::Manifold solid(data);
    if (solid.Status() != manifold::Manifold::Error::NoError) {
        return Out::Failure("The mesh is damaged. Repair it first");
    }
    if (solid.Volume() < 0.0) {
        return Out::Failure("The mesh is turned inside out. Repair it first");
    }
    return Out::Success(std::move(solid));
}

Result<Triangles> FromManifold(const manifold::Manifold& solid, const std::string& whenEmpty) {
    if (solid.Status() != manifold::Manifold::Error::NoError) {
        return Result<Triangles>::Failure("The meshes could not be combined");
    }
    if (solid.IsEmpty()) {
        return Result<Triangles>::Failure(whenEmpty);
    }
    if (solid.NumTri() > kMaxTriangles) {
        return Result<Triangles>::Failure("The result would have too many triangles");
    }
    const auto data = solid.GetMeshGL64();
    Triangles out;
    const auto step = static_cast<std::size_t>(data.numProp);
    for (std::size_t i = 0; i + 2 < data.vertProperties.size(); i += step) {
        out.points.push_back({data.vertProperties[i], data.vertProperties[i + 1], data.vertProperties[i + 2]});
    }
    for (std::size_t i = 0; i + 2 < data.triVerts.size(); i += 3) {
        out.corners.push_back({static_cast<std::uint32_t>(data.triVerts[i]), static_cast<std::uint32_t>(data.triVerts[i + 1]),
                               static_cast<std::uint32_t>(data.triVerts[i + 2])});
    }
    return Result<Triangles>::Success(std::move(out));
}

Result<manifold::Manifold> LevelOf(const DistanceField& field, double length, double depth) {
    using Out = Result<manifold::Manifold>;
    const double around = std::max(0.0, -depth) + 2.0 * length;
    const Vec3 low = field.Low() - Vec3{around, around, around}, high = field.High() + Vec3{around, around, around};
    const Vec3 size = high - low;
    if (!(length > 0.0) || size.x * size.y * size.z / (length * length * length) > kMaxCells) {
        return Out::Failure("The triangles would be too small. Enter a longer side");
    }
    // Far from the surface, one distance is enough for a whole block of points.
    constexpr double kBlock = 3.0;
    const double block = kBlock * length;
    const auto count = [&](double side) { return static_cast<std::size_t>(side / block) + 2; };
    const std::size_t nx = count(size.x), ny = count(size.y), nz = count(size.z);
    constexpr double kUnknown = std::numeric_limits<double>::max();
    std::vector<double> known(nx * ny * nz, kUnknown);
    const double reach = 0.87 * block + 1.1 * length; // From the middle of a block to its corners, and one point more
    const auto deeper = [&](manifold::vec3 p) {
        const auto cell = [&](double at, double from, std::size_t most) {
            return std::min(static_cast<std::size_t>(std::max(0.0, (at - from) / block)), most - 1);
        };
        const std::size_t i = cell(p.x, low.x, nx), j = cell(p.y, low.y, ny), k = cell(p.z, low.z, nz);
        double& middle = known[(i * ny + j) * nz + k];
        if (middle == kUnknown) {
            const auto at = [&](double from, std::size_t c) { return from + (static_cast<double>(c) + 0.5) * block; };
            middle = field.Depth({at(low.x, i), at(low.y, j), at(low.z, k)});
        }
        if (std::abs(middle - depth) > reach) {
            return middle;
        }
        // No surface between the middle of the block and the point: both are on the same side.
        const Vec3 point{p.x, p.y, p.z};
        const double away = 0.87 * block + length;
        if (std::abs(middle) > away) {
            return std::copysign(field.NearestTo(point, std::abs(middle) + away).distance, middle);
        }
        return field.Depth(point);
    };
    // The lambda keeps its notes in `known`, so this has to stay on one thread.
    const auto solid = manifold::Manifold::LevelSet(deeper, manifold::Box({low.x, low.y, low.z}, {high.x, high.y, high.z}),
                                                    length, depth, length * 1.0e-3, false);
    if (solid.Status() != manifold::Manifold::Error::NoError) {
        return Out::Failure("The surface could not be followed");
    }
    return Out::Success(solid);
}

} // namespace spark3d::meshedit
