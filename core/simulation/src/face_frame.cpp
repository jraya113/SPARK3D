// The middle, the area and the axis of faces.
#include "spark3d/simulation/deck.hpp"

#include "integrate.hpp"
#include "vec.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>
#include <vector>

namespace spark3d::simulation {

using meshing::VolumeMesh;

FaceFrame FrameOf(const VolumeMesh& mesh, const std::vector<int>& faces) {
    FaceFrame frame;
    Matrix<3> spread{}; // Of the normals
    ForEachPoint(mesh, faces, [&](const SurfacePoint& p) {
        frame.area += p.area;
        frame.center = Plus(frame.center, Times(p.at, p.area));
        frame.normal = Plus(frame.normal, Times(p.normal, p.area));
        const auto n = Values(p.normal);
        for (std::size_t i = 0; i < 3; ++i) {
            for (std::size_t k = 0; k < 3; ++k) {
                spread[i][k] += n[i] * n[k] * p.area;
            }
        }
    });
    if (!(frame.area > 0.0)) {
        return frame;
    }
    frame.center = Times(frame.center, 1.0 / frame.area);
    frame.normal = Times(frame.normal, 1.0 / frame.area);
    frame.axis = Unit(frame.normal);

    // The normals of a cylinder all lie across its axis, but not along one line.
    const auto modes = EigenOf(spread);
    if (modes.values[0] > 1.0e-3 * frame.area || modes.values[1] < 1.0e-3 * frame.area) {
        return frame;
    }
    const auto& v = modes.vectors[0];
    Vec3 axis{v[0], v[1], v[2]};
    const double sign = std::abs(axis.z) > 0.5 ? axis.z : std::abs(axis.y) > 0.5 ? axis.y : axis.x;
    axis = Times(axis, sign < 0.0 ? -1.0 : 1.0);

    // The point that all lines along the normals pass closest to.
    Matrix<3> a{};
    std::array<double, 3> b{};
    const auto add = [&](const Vec3& along, const Vec3& through, double weight) {
        const auto n = Values(along);
        const auto p = Values(through);
        for (std::size_t i = 0; i < 3; ++i) {
            for (std::size_t k = 0; k < 3; ++k) {
                const double m = weight * ((i == k ? 1.0 : 0.0) - n[i] * n[k]);
                a[i][k] += m;
                b[i] += m * p[k];
            }
        }
    };
    std::vector<std::pair<Vec3, Vec3>> lines; // Normal and place, without the part along the axis
    double off = 0.0;
    ForEachPoint(mesh, faces, [&](const SurfacePoint& p) {
        const Vec3 r = Minus(p.at, frame.center);
        lines.emplace_back(Unit(Minus(p.normal, Times(axis, Dot(p.normal, axis)))), Minus(r, Times(axis, Dot(r, axis))));
        add(lines.back().first, lines.back().second, p.area);
    });
    for (std::size_t i = 0; i < 3; ++i) { // Keeps the point at the middle along the axis.
        for (std::size_t k = 0; k < 3; ++k) {
            a[i][k] += frame.area * Values(axis)[i] * Values(axis)[k];
        }
    }
    const auto solved = EigenOf(a);
    std::array<double, 3> x{};
    for (std::size_t m = 0; m < 3; ++m) {
        if (solved.values[m] < 1.0e-6 * frame.area) {
            return frame;
        }
        double along = 0.0;
        for (std::size_t i = 0; i < 3; ++i) {
            along += solved.vectors[m][i] * b[i];
        }
        for (std::size_t i = 0; i < 3; ++i) {
            x[i] += solved.vectors[m][i] * along / solved.values[m];
        }
    }
    const Vec3 middle{x[0], x[1], x[2]};
    double reach = 0.0;
    for (const auto& [n, p] : lines) {
        const Vec3 r = Minus(p, middle);
        off = std::max(off, Length(Minus(r, Times(n, Dot(r, n)))));
        reach = std::max(reach, Length(r));
    }
    if (off > 0.05 * reach) {
        return frame; // The faces are round, but not around one axis.
    }
    frame.center = Plus(frame.center, middle);
    frame.axis = axis;
    frame.round = true;
    return frame;
}

} // namespace spark3d::simulation
