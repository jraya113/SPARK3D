#include "spark3d/meshedit/lattice.hpp"

#include "lattice_cells.hpp"
#include "topology.hpp"
#include "vectors.hpp"

#include "spark3d/meshedit/distance_field.hpp"

#ifdef SPARK3D_HAS_MANIFOLD
#include "solids.hpp"
#endif

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <numeric>
#include <string>
#include <vector>

namespace spark3d::meshedit {

double ThicknessOf(const Lattice& lattice, double solidity) {
    const LatticeCells cells(lattice);
    return 2.0 * cells.LevelFor(solidity) * cells.Scale();
}

#ifdef SPARK3D_HAS_MANIFOLD

namespace {

using Out = Result<Triangles>;

constexpr double kMaxPoints = 2.5e7; // Some ten seconds
/// Pieces smaller than this share of the largest one hang on to nothing and fall off.
constexpr double kCrumb = 0.02;

std::string ProblemOf(const Lattice& s, double bodySize) {
    const auto isShare = [](double v) { return v >= 0.02 && v <= 0.95; };
    const auto isSize = [](double v) { return v > 0.0 && v <= 1.0e6; };
    if (!isSize(s.size.x) || !isSize(s.size.y) || !isSize(s.size.z)) {
        return "Enter a size of the cells above 0 and up to 1000 m";
    }
    const auto isPlace = [](const Vec3& v) { return Length(v) <= 1.0e9; }; // Not for numbers that are infinite
    if (!isPlace(s.shift) || !isPlace(s.turnDeg)) {
        return "Enter smaller numbers to move or turn the cells";
    }
    if (!isShare(s.solidity) || (s.spread != LatticeSpread::Even && !isShare(s.endSolidity))) {
        return "Enter a share of material from 2 to 95 %";
    }
    if (s.spread == LatticeSpread::NearFaces && !(s.blend > 0.0)) {
        return "Enter a distance above 0 for the change of material";
    }
    if (s.spread == LatticeSpread::Along && !(Length(s.direction) > 0.0)) {
        return "Select a direction for the change of material";
    }
    if (s.skin < 0.0 || s.skin > 0.5 * bodySize) {
        return "Enter a thickness of the skin that fits the body";
    }
    return {};
}

/// Leaves out the small pieces that hang on to nothing.
Triangles WithoutCrumbs(Triangles mesh) {
    std::vector<std::uint32_t> group(mesh.points.size());
    std::iota(group.begin(), group.end(), 0u);
    const auto rootOf = [&](std::uint32_t i) {
        while (group[i] != i) {
            group[i] = group[group[i]];
            i = group[i];
        }
        return i;
    };
    for (const auto& c : mesh.corners) {
        group[rootOf(c[1])] = rootOf(c[0]);
        group[rootOf(c[2])] = rootOf(c[0]);
    }
    std::vector<double> volume(mesh.points.size(), 0.0);
    for (const auto& c : mesh.corners) {
        const Vec3 &a = mesh.points[c[0]], &b = mesh.points[c[1]], &d = mesh.points[c[2]];
        volume[rootOf(c[0])] += Dot(a, Cross(b, d)) / 6.0;
    }
    // The outside of a hollow space is a piece of its own, with a volume below 0. It stays.
    const double least = kCrumb * *std::max_element(volume.begin(), volume.end());
    const auto falls = [&](const auto& c) {
        const double v = volume[rootOf(c[0])];
        return v >= 0.0 && v < least;
    };
    if (std::erase_if(mesh.corners, falls) > 0) {
        mesh = WithoutLoosePoints(mesh);
    }
    return mesh;
}

} // namespace

Out FillWithLattice(const Triangles& mesh, const Lattice& s, const LatticeFaces& faces) {
    const auto body = ToManifold(mesh);
    if (!body) {
        return Out::Failure(body.error);
    }
    if (const auto problem = ProblemOf(s, SizeOf(mesh)); !problem.empty()) {
        return Out::Failure(problem);
    }
    const LatticeCells cells(s);
    const double thinShare = s.spread == LatticeSpread::Even ? s.solidity : std::min(s.solidity, s.endSolidity);
    const double thin = 2.0 * cells.LevelFor(thinShare) * cells.Scale();
    const double smallest = std::min({s.size.x, s.size.y, s.size.z});
    // Triangles longer than a wall is thick would tear holes into it.
    const bool isDraft = s.detail < 0.0;
    const double detail = std::clamp(s.detail, 0.0, 1.0);
    double length = std::min(thin * (0.95 - 0.55 * detail), smallest * (0.16 - 0.1 * detail));
    if (s.cell == LatticeCell::Cross || s.cell == LatticeCell::XCell || s.cell == LatticeCell::Octet) {
        length *= 0.75; // Coarse triangles make a round rod thinner.
    }
    if (s.skin > 0.0) {
        length = std::min(length, 0.75 * s.skin);
    }

    const auto box = body.value.BoundingBox();
    const Vec3 around{length, length, length};
    const Vec3 low = Vec3{box.min.x, box.min.y, box.min.z} - around, high = Vec3{box.max.x, box.max.y, box.max.z} + around;
    const Vec3 size = high - low;
    // Manifold's grid has two points in each cube of this length.
    if (!(2.0 * size.x * size.y * size.z / (length * length * length) <= kMaxPoints)) {
        return Out::Failure("The cells are too small for this body. Enter larger cells, more material or a coarser surface");
    }

    const Vec3 along = Unit(s.direction);
    double start = 0.0, reach = 1.0;
    if (s.spread == LatticeSpread::Along) {
        double least = Dot(mesh.points.front(), along), most = least;
        for (const auto& p : mesh.points) {
            least = std::min(least, Dot(p, along));
            most = std::max(most, Dot(p, along));
        }
        start = least;
        reach = std::max(most - least, 1.0e-9);
    }
    const auto fieldOf = [&](const Triangles& chosen) {
        return std::make_unique<DistanceField>(chosen.corners.empty() ? mesh : chosen);
    };
    const auto nearby = s.spread == LatticeSpread::NearFaces ? fieldOf(faces.nearby) : nullptr;
    const auto covered = s.skin > 0.0 ? fieldOf(faces.covered) : nullptr;

    // Positive in the material, about in mm.
    const auto material = [&](manifold::vec3 at) {
        const Vec3 p{at.x, at.y, at.z};
        double share = s.solidity;
        if (s.spread == LatticeSpread::Along) {
            share += (s.endSolidity - s.solidity) * std::clamp((Dot(p, along) - start) / reach, 0.0, 1.0);
        } else if (nearby) {
            const double away = std::min(nearby->NearestTo(p, s.blend).distance, s.blend) / s.blend;
            share = s.endSolidity + (s.solidity - s.endSolidity) * away;
        }
        double value = (cells.LevelFor(share) - cells.At(p)) * cells.Scale();
        if (covered) {
            const double most = s.skin + 2.0 * length;
            const double wall = s.skin - std::min(covered->NearestTo(p, most).distance, most);
            // A little round where the lattice meets the skin. A sharp corner there gives triangles that
            // lie on each other, and other commands would see no closed mesh.
            const double round = 0.5 * length, part = std::max(round - std::abs(value - wall), 0.0) / round;
            value = std::max(value, wall) + 0.25 * part * part * round;
        }
        return value;
    };
    auto made = Out::Failure({});
    for (int attempt = 0; attempt < 3; ++attempt) {
        // The fields answer from any thread, as they only read.
        auto solid = manifold::Manifold::LevelSet(material, manifold::Box({low.x, low.y, low.z}, {high.x, high.y, high.z}), length,
                                                  0.0, length * 1.0e-2, true);
        if (solid.Status() != manifold::Manifold::Error::NoError) {
            return Out::Failure("The lattice could not be made");
        }
        solid = solid ^ body.value;
        if (!isDraft) {
            solid = solid.Simplify(length * 0.02);
        }
        made = FromManifold(solid, "Nothing is left of the body. Enter smaller cells or more material");
        if (!made) {
            return made;
        }
        made.value = WithoutCrumbs(std::move(made.value));
        // Rarely, two walls touch in a line. Another grid moves them apart.
        if (isDraft || CheckMesh(kernel::JoinCorners(made.value)).Closed()) {
            break;
        }
        length *= 0.97;
    }
    return made;
}

#else

Result<Triangles> FillWithLattice(const Triangles&, const Lattice&, const LatticeFaces&) {
    return Result<Triangles>::Failure("This version of Spark Designer cannot do this. Use the desktop version");
}

#endif

} // namespace spark3d::meshedit
