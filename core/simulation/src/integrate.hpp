#pragma once

#include "spark3d/meshing/volume_mesh.hpp"
#include "vec.hpp"

#include <vector>

namespace spark3d::simulation {

/// A point at which something is added up over the curved triangles of some faces.
struct SurfacePoint {
    const meshing::VolumeMesh::Triangle* triangle = nullptr;
    std::array<double, 6> shape{}; // How much each node of the triangle counts here
    Vec3 at;
    Vec3 normal;       // Outward, with length 1
    double area = 0.0; // That this point stands for
};

template <typename Use>
void ForEachPoint(const meshing::VolumeMesh& mesh, const std::vector<int>& faces, const Use& use) {
    constexpr double a = 0.445948490915965;
    constexpr double b = 0.091576213509771;
    constexpr double wa = 0.223381589678011;
    constexpr double wb = 0.109951743655322;
    constexpr double points[6][4] = {{1 - 2 * a, a, a, wa}, {a, 1 - 2 * a, a, wa}, {a, a, 1 - 2 * a, wa},
                                     {1 - 2 * b, b, b, wb}, {b, 1 - 2 * b, b, wb}, {b, b, 1 - 2 * b, wb}};
    for (const int face : faces) {
        for (const auto& t : mesh.faces[static_cast<std::size_t>(face)].triangles) {
            for (const auto& l : points) {
                SurfacePoint p;
                p.triangle = &t;
                p.shape = {l[0] * (2 * l[0] - 1), l[1] * (2 * l[1] - 1), l[2] * (2 * l[2] - 1),
                           4 * l[0] * l[1],       4 * l[1] * l[2],       4 * l[2] * l[0]};
                const double du[6] = {1 - 4 * l[0], 4 * l[1] - 1, 0, 4 * (l[0] - l[1]), 4 * l[2], -4 * l[2]};
                const double dv[6] = {1 - 4 * l[0], 0, 4 * l[2] - 1, -4 * l[1], 4 * l[1], 4 * (l[0] - l[2])};
                Vec3 u;
                Vec3 v;
                for (std::size_t i = 0; i < 6; ++i) {
                    const Vec3& node = mesh.nodes[static_cast<std::size_t>(t[i])];
                    p.at = Plus(p.at, Times(node, p.shape[i]));
                    u = Plus(u, Times(node, du[i]));
                    v = Plus(v, Times(node, dv[i]));
                }
                const Vec3 n = Cross(u, v);
                p.normal = Unit(n);
                p.area = 0.5 * l[3] * Length(n);
                use(p);
            }
        }
    }
}

/// The same for the inside of the elements.
struct VolumePoint {
    const meshing::VolumeMesh::Tetrahedron* element = nullptr;
    std::array<double, 10> shape{};
    Vec3 at;
    double volume = 0.0;
};

template <typename Use>
void ForEachPoint(const meshing::VolumeMesh& mesh, const Use& use) {
    constexpr int ends[6][2] = {{0, 1}, {1, 2}, {2, 0}, {0, 3}, {1, 3}, {2, 3}};
    constexpr double s = 1.0 / 6;
    constexpr double points[5][5] = {{0.25, 0.25, 0.25, 0.25, -0.8}, {0.5, s, s, s, 0.45}, {s, 0.5, s, s, 0.45},
                                     {s, s, 0.5, s, 0.45},           {s, s, s, 0.5, 0.45}};
    for (const auto& e : mesh.elements) {
        for (const auto& l : points) {
            VolumePoint p;
            p.element = &e;
            double slope[10][4]{};
            for (std::size_t i = 0; i < 4; ++i) {
                p.shape[i] = l[i] * (2 * l[i] - 1);
                slope[i][i] = 4 * l[i] - 1;
            }
            for (std::size_t i = 0; i < 6; ++i) {
                p.shape[4 + i] = 4 * l[ends[i][0]] * l[ends[i][1]];
                slope[4 + i][ends[i][0]] = 4 * l[ends[i][1]];
                slope[4 + i][ends[i][1]] = 4 * l[ends[i][0]];
            }
            Vec3 d[3];
            for (std::size_t n = 0; n < 10; ++n) {
                const Vec3& node = mesh.nodes[static_cast<std::size_t>(e[n])];
                p.at = Plus(p.at, Times(node, p.shape[n]));
                for (std::size_t k = 0; k < 3; ++k) {
                    d[k] = Plus(d[k], Times(node, slope[n][k + 1] - slope[n][0]));
                }
            }
            p.volume = l[4] * Dot(Cross(d[0], d[1]), d[2]) / 6.0;
            use(p);
        }
    }
}

[[nodiscard]] inline double Volume(const meshing::VolumeMesh& mesh) {
    double sum = 0.0;
    ForEachPoint(mesh, [&sum](const VolumePoint& p) { sum += p.volume; });
    return sum;
}

} // namespace spark3d::simulation
