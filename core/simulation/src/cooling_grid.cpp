#include "cooling_grid.hpp"

#include "in_parallel.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/occt_shape.hpp"
#include "vec.hpp"

#include <BRepBuilderAPI_Copy.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRep_Tool.hxx>
#include <Poly_Triangulation.hxx>
#include <TopExp_Explorer.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <gp_Trsf.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

namespace spark3d::simulation {

namespace {

constexpr double kGrowth = 1.3;             // Of the boxes, away from a surface
constexpr std::size_t kMostCells = 3000000; // With a size of the user
constexpr double kMostLines = 1.0e6;        // Across one axis. More would not fit into the memory, or into the number of cells
constexpr double kStraight = 0.9999;        // Cosine of the angle to an axis

kernel::Triangles TrianglesIn(const kernel::Shape& shape, double size) {
    kernel::Triangles out;
    const TopoDS_Shape copy = BRepBuilderAPI_Copy(kernel::OcctShape(shape), true, false).Shape(); // The model keeps its own triangles.
    BRepMesh_IncrementalMesh(copy, std::max(size / 1000.0, 1.0e-3), false, 0.35, true);
    for (TopExp_Explorer it(copy, TopAbs_FACE); it.More(); it.Next()) {
        const TopoDS_Face& face = TopoDS::Face(it.Current());
        TopLoc_Location place;
        const auto mesh = BRep_Tool::Triangulation(face, place);
        if (mesh.IsNull()) {
            continue;
        }
        const auto first = static_cast<std::uint32_t>(out.points.size());
        for (int i = 1; i <= mesh->NbNodes(); ++i) {
            const auto p = mesh->Node(i).Transformed(place.Transformation());
            out.points.push_back({p.X(), p.Y(), p.Z()});
        }
        for (int i = 1; i <= mesh->NbTriangles(); ++i) {
            int a = 0;
            int b = 0;
            int c = 0;
            mesh->Triangle(i).Get(a, b, c);
            if (face.Orientation() == TopAbs_REVERSED) {
                std::swap(b, c);
            }
            out.corners.push_back({first + static_cast<std::uint32_t>(a - 1), first + static_cast<std::uint32_t>(b - 1), first + static_cast<std::uint32_t>(c - 1)});
        }
    }
    return out;
}

struct Plane {
    double at = 0.0;
    double weight = 0.0; // The area that lies in it, in mm2. Ends of a part count more
};

/// The planes that stay when those that are too close to a more important one are left out.
std::vector<Plane> Separate(std::vector<Plane> planes, double gap) {
    std::ranges::stable_sort(planes, [](const Plane& a, const Plane& b) { return a.weight > b.weight; });
    std::vector<Plane> kept;
    for (const auto& p : planes) {
        const auto close = std::ranges::find_if(kept, [&](const Plane& k) { return std::abs(k.at - p.at) < gap; });
        if (close == kept.end()) {
            kept.push_back(p);
        }
    }
    std::ranges::sort(kept, {}, &Plane::at);
    return kept;
}

/// Boxes from one plane to the next, small beside the surfaces and larger away from them. Nothing when there would be too many.
std::vector<double> LinesBetween(const std::vector<Plane>& planes, double low, double high, double fine, double coarse, double least) {
    double largest = 0.0;
    for (const auto& p : planes) {
        largest = std::max(largest, p.weight);
    }
    // How large a box may be at this place
    const auto sizeAt = [&](double x) {
        double size = x < planes.front().at || x > planes.back().at ? std::numeric_limits<double>::max() : coarse;
        for (const auto& p : planes) {
            const double first = p.weight >= 0.1 * largest ? fine : std::min(3.0 * fine, coarse);
            size = std::min(size, first + (kGrowth - 1.0) * std::abs(x - p.at));
        }
        return size;
    };
    std::vector<double> stops{low};
    for (const auto& p : planes) {
        stops.push_back(p.at);
    }
    stops.push_back(high);
    std::vector<double> lines{low};
    for (std::size_t i = 0; i + 1 < stops.size(); ++i) {
        const double from = stops[i];
        const double to = stops[i + 1];
        if (to - from < 0.5 * least) {
            continue;
        }
        // The number of boxes is the integral of 1 / size. Then each one takes an equal share of it.
        constexpr int kParts = 400;
        std::vector<double> sum(kParts + 1, 0.0);
        for (int k = 0; k < kParts; ++k) {
            sum[static_cast<std::size_t>(k) + 1] = sum[static_cast<std::size_t>(k)] + (to - from) / kParts / sizeAt(from + (k + 0.5) * (to - from) / kParts);
        }
        const double wantedCount = std::ceil(sum.back() - 0.2);
        if (!(wantedCount + static_cast<double>(lines.size()) < kMostLines)) {
            return {};
        }
        const int count = std::max(1, static_cast<int>(wantedCount));
        std::size_t k = 0;
        for (int n = 1; n < count; ++n) {
            const double wanted = sum.back() * n / count;
            while (sum[k + 1] < wanted) {
                ++k;
            }
            const double share = (static_cast<double>(k) + (wanted - sum[k]) / (sum[k + 1] - sum[k])) / kParts;
            lines.push_back(from + share * (to - from));
        }
        lines.push_back(to);
    }
    return lines;
}

/// Marks the boxes whose middle is inside the closed surface, by counting how often a line along X crosses it.
void Fill(AirGrid& grid, const std::array<std::vector<double>, 3>& middle, const kernel::Triangles& surface, int part) {
    const std::size_t rows = middle[1].size();
    std::vector<std::vector<double>> crossings(rows * middle[2].size());
    // A line exactly through an edge would count twice or not at all.
    const double nudgeY = 1.234567e-7 * (middle[1].back() - middle[1].front());
    const double nudgeZ = 2.718281e-7 * (middle[2].back() - middle[2].front());
    const auto range = [](const std::vector<double>& places, double from, double to) {
        return std::pair{static_cast<std::size_t>(std::ranges::lower_bound(places, from) - places.begin()), static_cast<std::size_t>(std::ranges::upper_bound(places, to) - places.begin())};
    };
    for (const auto& t : surface.corners) {
        const Vec3& a = surface.points[t[0]];
        const Vec3& b = surface.points[t[1]];
        const Vec3& c = surface.points[t[2]];
        const double whole = (b.y - a.y) * (c.z - a.z) - (b.z - a.z) * (c.y - a.y);
        if (whole == 0.0) {
            continue;
        }
        const auto [firstY, endY] = range(middle[1], std::min({a.y, b.y, c.y}) - 2.0 * nudgeY, std::max({a.y, b.y, c.y}));
        const auto [firstZ, endZ] = range(middle[2], std::min({a.z, b.z, c.z}) - 2.0 * nudgeZ, std::max({a.z, b.z, c.z}));
        for (std::size_t k = firstZ; k < endZ; ++k) {
            for (std::size_t j = firstY; j < endY; ++j) {
                const double y = middle[1][j] + nudgeY - a.y;
                const double z = middle[2][k] + nudgeZ - a.z;
                const double s = (y * (c.z - a.z) - z * (c.y - a.y)) / whole;
                const double r = (z * (b.y - a.y) - y * (b.z - a.z)) / whole;
                if (s >= 0.0 && r >= 0.0 && s + r <= 1.0) {
                    crossings[j + rows * k].push_back(a.x + s * (b.x - a.x) + r * (c.x - a.x));
                }
            }
        }
    }
    ForAll<8>(crossings.size(), [&](std::size_t row) {
        auto& at = crossings[row];
        std::ranges::sort(at);
        for (std::size_t n = 0; n + 1 < at.size(); n += 2) {
            const auto [first, end] = range(middle[0], at[n], at[n + 1]);
            for (std::size_t i = first; i < end; ++i) {
                grid.solid[grid.At(i, row % rows, row / rows)] = part;
            }
        }
    });
}

} // namespace

kernel::Result<CoolingGrid> DivideForCooling(const std::vector<kernel::Shape>& parts, const CoolingGridOptions& options) {
    using Out = kernel::Result<CoolingGrid>;
    CoolingGrid out;
    out.low.fill(std::numeric_limits<double>::max());
    out.high.fill(std::numeric_limits<double>::lowest());
    std::array<std::vector<Plane>, 3> planes;
    double straight = 0.0;
    double slanted = 0.0;
    for (const auto& part : parts) {
        const auto box = kernel::KernelAdapter::ComputeBoundingBox(part);
        if (!box) {
            return Out::Failure(box.error);
        }
        const auto low = Values(box.value.min);
        const auto high = Values(box.value.max);
        for (std::size_t a = 0; a < 3; ++a) {
            out.low[a] = std::min(out.low[a], low[a]);
            out.high[a] = std::max(out.high[a], high[a]);
        }
        const std::array<double, 3> area{(high[1] - low[1]) * (high[2] - low[2]), (high[2] - low[2]) * (high[0] - low[0]), (high[0] - low[0]) * (high[1] - low[1])};
        for (std::size_t a = 0; a < 3; ++a) {
            planes[a].push_back({low[a], area[a]});
            planes[a].push_back({high[a], area[a]});
        }
        for (const auto& face : kernel::KernelAdapter::EnumerateFaces(part)) {
            const auto normal = Values(face.normal);
            bool follows = false;
            for (std::size_t a = 0; a < 3 && face.surfaceType == kernel::FaceSurfaceType::Plane; ++a) {
                if (std::abs(normal[a]) > kStraight) {
                    planes[a].push_back({Values(face.centroid)[a], face.area});
                    follows = true;
                }
            }
            (follows ? straight : slanted) += face.area;
        }
    }
    out.slanted = straight + slanted > 0.0 ? slanted / (straight + slanted) : 0.0;
    double size = 0.0;
    for (std::size_t a = 0; a < 3; ++a) {
        size = std::hypot(size, out.high[a] - out.low[a]);
    }
    if (!(size > 0.0)) {
        return Out::Failure("The bodies have no size");
    }
    for (std::size_t a = 0; a < 3; ++a) {
        for (const double at : options.planes[a]) {
            planes[a].push_back({at, 0.0});
        }
    }
    const bool automatic = !(options.size > 0.0);
    double fine = automatic ? size / 180.0 : options.size;
    for (int round = 0;; ++round) {
        const double least = std::min(0.4 * fine, size / 400.0);
        for (std::size_t a = 0; a < 3; ++a) {
            const auto kept = Separate(planes[a], least);
            const double low = std::min(out.low[a], kept.front().at) - options.margin[a][0] * size;
            const double high = std::max(out.high[a], kept.back().at) + options.margin[a][1] * size;
            out.grid.lines[a] = LinesBetween(kept, low, high, fine, 4.0 * fine, least);
        }
        const bool fits = std::ranges::none_of(out.grid.lines, [](const auto& lines) { return lines.empty(); });
        const std::size_t cells = fits ? out.grid.Cells() : std::numeric_limits<std::size_t>::max();
        if (cells <= (automatic ? options.most : kMostCells)) {
            break;
        }
        if (!automatic) {
            return Out::Failure("The cells are too small for the size of the parts. Choose a larger size in Mesh Settings");
        }
        if (round > 30) {
            return Out::Failure("The parts have too many small details. Take some of them out of the study");
        }
        fine *= 1.12;
    }
    std::array<std::vector<double>, 3> middle;
    for (std::size_t a = 0; a < 3; ++a) {
        for (std::size_t i = 0; i < out.grid.Count(a); ++i) {
            middle[a].push_back(0.5 * (out.grid.lines[a][i] + out.grid.lines[a][i + 1]));
        }
    }
    out.grid.solid.assign(out.grid.Cells(), -1);
    for (std::size_t p = 0; p < parts.size(); ++p) {
        out.surfaces.push_back(TrianglesIn(parts[p], size));
        Fill(out.grid, middle, out.surfaces.back(), static_cast<int>(p));
    }
    for (auto& axis : out.grid.lines) {
        for (double& at : axis) {
            at *= 1.0e-3; // To meters
        }
    }
    return Out::Success(std::move(out));
}

} // namespace spark3d::simulation
