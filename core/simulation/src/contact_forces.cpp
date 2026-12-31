#include "contact_forces.hpp"

#include "stiffness.hpp"

#include <algorithm>
#include <set>

namespace spark3d::simulation {

namespace {

using Forces = std::array<Vec3, 10>;

/// How fast the share of each node changes along X, Y and Z at a point of the element. `scale` becomes six
/// times the volume of the element there.
std::array<Vec3, 10> SlopesAt(const std::array<Vec3, 10>& nodes, const std::array<double, 4>& l, double& scale) {
    constexpr std::size_t ends[6][2] = {{0, 1}, {1, 2}, {2, 0}, {0, 3}, {1, 3}, {2, 3}};
    double by[10][4]{};
    for (std::size_t i = 0; i < 4; ++i) {
        by[i][i] = 4 * l[i] - 1;
    }
    for (std::size_t i = 0; i < 6; ++i) {
        by[4 + i][ends[i][0]] = 4 * l[ends[i][1]];
        by[4 + i][ends[i][1]] = 4 * l[ends[i][0]];
    }
    Matrix<3> d{};
    for (std::size_t n = 0; n < 10; ++n) {
        const auto at = Values(nodes[n]);
        for (std::size_t r = 0; r < 3; ++r) {
            for (std::size_t c = 0; c < 3; ++c) {
                d[r][c] += (by[n][r + 1] - by[n][0]) * at[c];
            }
        }
    }
    scale = Dot({d[0][0], d[0][1], d[0][2]}, Cross({d[1][0], d[1][1], d[1][2]}, {d[2][0], d[2][1], d[2][2]}));
    const auto inverse = InverseOf(d);
    std::array<Vec3, 10> out;
    for (std::size_t n = 0; n < 10; ++n) {
        const std::array<double, 3> local{by[n][1] - by[n][0], by[n][2] - by[n][0], by[n][3] - by[n][0]};
        const auto along = [&](std::size_t c) { return inverse[c][0] * local[0] + inverse[c][1] * local[1] + inverse[c][2] * local[2]; };
        out[n] = {along(0), along(1), along(2)};
    }
    return out;
}

/// With the same four points as CalculiX, so that its forces come out and not similar ones.
Forces ForcesOf(const std::array<Vec3, 10>& nodes, const std::array<Vec3, 10>& moved, const Material& material) {
    constexpr double a = 0.585410196624969;
    constexpr double b = 0.138196601125011;
    const double shear = material.youngMPa / (2.0 * (1.0 + material.poisson));
    const double lame = 2.0 * shear * material.poisson / (1.0 - 2.0 * material.poisson);
    Forces out{};
    for (std::size_t point = 0; point < 4; ++point) {
        std::array<double, 4> l{b, b, b, b};
        l[point] = a;
        double scale = 0.0;
        const auto slope = SlopesAt(nodes, l, scale);
        Matrix<3> g{}; // How the movement changes: g[i][j] is that of i along j.
        for (std::size_t n = 0; n < 10; ++n) {
            const auto u = Values(moved[n]);
            const auto s = Values(slope[n]);
            for (std::size_t i = 0; i < 3; ++i) {
                for (std::size_t j = 0; j < 3; ++j) {
                    g[i][j] += u[i] * s[j];
                }
            }
        }
        const double weight = scale / 24.0;
        const double same = lame * (g[0][0] + g[1][1] + g[2][2]);
        for (std::size_t n = 0; n < 10; ++n) {
            const auto s = Values(slope[n]);
            std::array<double, 3> f{};
            for (std::size_t i = 0; i < 3; ++i) {
                f[i] = same * s[i];
                for (std::size_t j = 0; j < 3; ++j) {
                    f[i] += shear * (g[i][j] + g[j][i]) * s[j];
                }
            }
            out[n] = Plus(out[n], Times({f[0], f[1], f[2]}, weight));
        }
    }
    return out;
}

} // namespace

std::optional<Vec3> ForceOnFaces(const StudyResult& result, const Deck& deck, std::size_t part, const std::vector<int>& faces) {
    const auto& study = result.study;
    const auto& step = result.steps.front();
    const bool warm = std::ranges::any_of(study.loads, [](const Load& load) { return load.kind == LoadKind::Warming; });
    if (study.kind == StudyKind::HeatStress || study.yields || study.largeMovement || deck.printed || warm ||
        step.displacement.size() != result.mesh.nodes.size() || step.force.size() != result.mesh.nodes.size()) {
        return std::nullopt;
    }
    std::set<int> on;
    for (const int face : faces) {
        for (const auto& triangle : result.mesh.faces[static_cast<std::size_t>(face)].triangles) {
            on.insert(triangle.begin(), triangle.end());
        }
    }
    std::set<int> cut;
    for (const auto& bolt : deck.bolts) {
        cut.insert(bolt.nodes.begin(), bolt.nodes.end());
    }
    Vec3 sum;
    for (std::size_t e = result.parts[part].elements.begin; e < result.parts[part].elements.end; ++e) {
        const auto& element = result.mesh.elements[e];
        if (std::ranges::none_of(element, [&on](int n) { return on.contains(n); })) {
            continue;
        }
        if (std::ranges::any_of(element, [&cut](int n) { return cut.contains(n); })) {
            return std::nullopt; // The nodes above the cut of a bolt have moved in another way.
        }
        std::array<Vec3, 10> nodes;
        std::array<Vec3, 10> moved;
        for (std::size_t i = 0; i < 10; ++i) {
            nodes[i] = result.mesh.nodes[static_cast<std::size_t>(element[i])];
            moved[i] = step.displacement[static_cast<std::size_t>(element[i])];
        }
        const auto forces = ForcesOf(nodes, moved, MaterialOf(study, part));
        for (std::size_t i = 0; i < 10; ++i) {
            if (on.contains(element[i])) {
                sum = Plus(sum, forces[i]);
            }
        }
    }
    for (const int n : on) { // Loads, supports, and other parts that are fixed to this one
        sum = Minus(sum, step.force[static_cast<std::size_t>(n)]);
    }
    return sum;
}

} // namespace spark3d::simulation
