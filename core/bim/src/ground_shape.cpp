#include "ground_shape.hpp"

#include "mesh_cut.hpp"
#include "special_shapes.hpp"
#include "triangulation.hpp"

#include "spark3d/bim/site_parts.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <map>
#include <set>
#include <utility>

namespace spark3d::bim {

namespace {

double Twice(const Point2& a, const Point2& b, const Point2& c) {
    return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
}

Point2 Flat(const Vec3& p) {
    return {p.x, p.y};
}

double VolumeOf(const ElementMesh& mesh) {
    double six = 0.0;
    const Vec3 o = mesh.points.empty() ? Vec3{} : mesh.points.front();
    for (const auto& t : mesh.triangles) {
        const auto at = [&](std::size_t i) { return Vec3{mesh.points[t[i]].x - o.x, mesh.points[t[i]].y - o.y, mesh.points[t[i]].z - o.z}; };
        const Vec3 a = at(0);
        const Vec3 b = at(1);
        const Vec3 c = at(2);
        six += a.x * (b.y * c.z - b.z * c.y) + a.y * (b.z * c.x - b.x * c.z) + a.z * (b.x * c.y - b.y * c.x);
    }
    return six / 6.0;
}

ElementMesh Upright(const Loop& edge, double bottom, double top) {
    ElementMesh mesh;
    std::vector<std::array<double, 2>> corners;
    std::transform(edge.begin(), edge.end(), std::back_inserter(corners), [](const auto& p) { return std::array{p.x, p.y}; });
    AddPushed(mesh, corners, TrianglesOf({edge}), {0.0, 0.0, top - bottom}, [&](double x, double y) { return Vec3{x, y, bottom}; });
    return mesh;
}

/// The surface with sides down to a flat bottom
ElementMesh SolidUnder(const GroundHeights& ground, double bottom) {
    ElementMesh mesh{ground.Points(), ground.Triangles(), {}};
    std::set<std::pair<std::uint32_t, std::uint32_t>> edges;
    for (const auto& t : ground.Triangles()) {
        for (std::size_t i = 0; i < 3; ++i) {
            edges.insert({t[i], t[(i + 1) % 3]});
        }
    }
    const auto count = static_cast<std::uint32_t>(mesh.points.size());
    for (std::uint32_t i = 0; i < count; ++i) {
        mesh.points.push_back({mesh.points[i].x, mesh.points[i].y, bottom});
    }
    std::map<std::uint32_t, std::uint32_t> next; // Along the border
    std::size_t sides = 0;
    for (const auto& [a, b] : edges) {
        if (!edges.contains({b, a})) {
            next[a] = b;
            ++sides;
            mesh.triangles.push_back({a, a + count, b + count});
            mesh.triangles.push_back({a, b + count, b});
        }
    }
    std::vector<std::uint32_t> border;
    for (std::uint32_t at = next.begin()->first; border.size() < sides && next.contains(at) && (border.empty() || at != border.front()); at = next[at]) {
        border.push_back(at);
    }
    Loop loop;
    for (const auto i : border) {
        loop.push_back(Flat(mesh.points[i]));
    }
    const auto lid = border.size() == sides ? TrianglesOf({loop}) : std::vector<std::array<std::uint32_t, 3>>{};
    if (lid.size() + 2 == sides) {
        for (const auto& t : lid) {
            mesh.triangles.push_back({border[t[0]] + count, border[t[2]] + count, border[t[1]] + count});
        }
    } else { // The border touches itself.
        for (const auto& t : ground.Triangles()) {
            mesh.triangles.push_back({t[0] + count, t[2] + count, t[1] + count});
        }
    }
    return mesh;
}

std::array<Point2, 4> Band(const Point2& a, const Point2& b, double width) {
    const double length = std::hypot(b.x - a.x, b.y - a.y);
    const Point2 way{(b.x - a.x) / length * width * 0.5, (b.y - a.y) / length * width * 0.5};
    const Point2 from{a.x - way.x, a.y - way.y}; // A little longer, so that corners are closed
    const Point2 to{b.x + way.x, b.y + way.y};
    return {Point2{from.x + way.y, from.y - way.x}, Point2{to.x + way.y, to.y - way.x}, Point2{to.x - way.y, to.y + way.x}, Point2{from.x - way.y, from.y + way.x}};
}

} // namespace

GroundHeights::GroundHeights(std::vector<Vec3> points, double otherwise) : points_(std::move(points)), otherwise_(otherwise) {
    std::vector<Point2> flat;
    std::transform(points_.begin(), points_.end(), std::back_inserter(flat), Flat);
    triangles_ = TrianglesBetween(flat);
}

double GroundHeights::At(const Point2& p) const {
    for (const auto& t : triangles_) {
        const Vec3& a = points_[t[0]];
        const Vec3& b = points_[t[1]];
        const Vec3& c = points_[t[2]];
        const double all = Twice(Flat(a), Flat(b), Flat(c));
        const double u = Twice(p, Flat(b), Flat(c)) / all;
        const double v = Twice(p, Flat(c), Flat(a)) / all;
        const double w = 1.0 - u - v;
        if (u >= -1e-9 && v >= -1e-9 && w >= -1e-9) {
            return u * a.z + v * b.z + w * c.z;
        }
    }
    return otherwise_;
}

GroundShape MakeGround(const std::vector<Vec3>& points, double depth, const std::vector<GroundPit>& pits) {
    const GroundHeights ground(points, 0.0);
    const auto [low, high] = std::minmax_element(points.begin(), points.end(), [](const auto& a, const auto& b) { return a.z < b.z; });
    GroundShape out{SolidUnder(ground, low->z - depth), 0.0};
    const double before = VolumeOf(out.mesh);
    for (const auto& pit : pits) {
        CutHole(out.mesh, Upright(pit.edge, pit.bottom, high->z + 1.0));
    }
    out.dugOut = std::max(0.0, before - VolumeOf(out.mesh));
    return out;
}

void AddRibbon(ElementMesh& mesh, const Loop& edge, double width, double gap, const GroundHeights& ground) {
    constexpr double kThick = 0.04;
    constexpr double kLongest = 2.0;
    constexpr std::size_t kMostPieces = 20000;
    std::size_t pieces = 0;
    for (std::size_t i = 0; i < edge.size(); ++i) {
        const Point2& a = edge[i];
        const Point2& b = edge[(i + 1) % edge.size()];
        const double length = std::hypot(b.x - a.x, b.y - a.y);
        const double wanted = gap > 0.0 ? 1.0 + gap : kLongest;
        const auto count = std::min<std::size_t>(kMostPieces, static_cast<std::size_t>(std::max(1.0, std::ceil(length / wanted - 1e-9))));
        for (std::size_t k = 0; k < count && length > 1e-6 && pieces < kMostPieces; ++k, ++pieces) {
            const double step = 1.0 / static_cast<double>(count);
            const double from = static_cast<double>(k) * step;
            const double to = from + step * (gap > 0.0 ? 1.0 / (1.0 + gap) : 1.0);
            const auto at = [&](double t) { return Point2{a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t}; };
            const auto corners = Band(at(from), at(to), width);
            const double heights[2] = {ground.At(at(from)) + 0.02, ground.At(at(to)) + 0.02};
            const auto first = static_cast<std::uint32_t>(mesh.points.size());
            for (const double up : {0.0, kThick}) {
                for (std::size_t c = 0; c < 4; ++c) {
                    mesh.points.push_back({corners[c].x, corners[c].y, heights[c == 1 || c == 2 ? 1 : 0] + up});
                }
            }
            static constexpr std::uint32_t kFaces[12][3] = {{0, 2, 1}, {0, 3, 2}, {4, 5, 6}, {4, 6, 7}, {0, 1, 5}, {0, 5, 4}, {1, 2, 6}, {1, 6, 5}, {2, 3, 7}, {2, 7, 6}, {3, 0, 4}, {3, 4, 7}};
            for (const auto& f : kFaces) {
                mesh.triangles.push_back({first + f[0], first + f[1], first + f[2]});
            }
        }
    }
}

Loop Inset(const Loop& edge, double distance) {
    Loop out;
    const std::size_t n = edge.size();
    const auto way = [&](std::size_t i) {
        const Point2& a = edge[i % n];
        const Point2& b = edge[(i + 1) % n];
        const double length = std::max(1e-12, std::hypot(b.x - a.x, b.y - a.y));
        return Point2{(b.x - a.x) / length, (b.y - a.y) / length};
    };
    for (std::size_t i = 0; i < n; ++i) {
        const Point2 before = way(i + n - 1);
        const Point2 after = way(i);
        const double sharp = std::max(0.1, 1.0 + before.x * after.x + before.y * after.y);
        out.push_back({edge[i].x - (before.y + after.y) * distance / sharp, edge[i].y + (before.x + after.x) * distance / sharp});
    }
    return out;
}

bool CrossesItself(const Loop& edge) {
    const std::size_t n = edge.size();
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t k = i + 2; k < n; ++k) {
            if (i == 0 && k == n - 1) {
                continue;
            }
            const Point2& a = edge[i];
            const Point2& b = edge[i + 1];
            const Point2& c = edge[k];
            const Point2& d = edge[(k + 1) % n];
            if (Twice(a, b, c) * Twice(a, b, d) < 0.0 && Twice(c, d, a) * Twice(c, d, b) < 0.0) {
                return true;
            }
        }
    }
    return false;
}

bool Holds(const Loop& edge, const Point2& p) {
    bool isInside = false;
    for (std::size_t i = 0, k = edge.size() - 1; i < edge.size(); k = i++) {
        if ((edge[i].y > p.y) != (edge[k].y > p.y) && p.x < (edge[k].x - edge[i].x) * (p.y - edge[i].y) / (edge[k].y - edge[i].y) + edge[i].x) {
            isInside = !isInside;
        }
    }
    return isInside;
}

double DistanceTo(const Loop& edge, const Point2& p) {
    double least = 1e300;
    for (std::size_t i = 0; i < edge.size(); ++i) {
        const Point2& a = edge[i];
        const Point2& b = edge[(i + 1) % edge.size()];
        const Point2 way{b.x - a.x, b.y - a.y};
        const double square = way.x * way.x + way.y * way.y;
        const double t = square > 0.0 ? std::clamp(((p.x - a.x) * way.x + (p.y - a.y) * way.y) / square, 0.0, 1.0) : 0.0;
        least = std::min(least, std::hypot(p.x - a.x - way.x * t, p.y - a.y - way.y * t));
    }
    return least;
}

std::vector<Vec3> Thinned(const std::vector<Vec3>& points, std::size_t most) {
    // Those at the same place first
    std::map<std::pair<double, double>, Vec3> places;
    for (const auto& p : points) {
        places.try_emplace({std::round(p.x * 1000.0), std::round(p.y * 1000.0)}, p);
    }
    std::vector<Vec3> all;
    std::transform(places.begin(), places.end(), std::back_inserter(all), [](const auto& each) { return each.second; });
    if (all.size() <= most || most == 0) {
        return all;
    }
    Vec3 low = all.front();
    Vec3 high = low;
    for (const auto& p : all) {
        low = {std::min(low.x, p.x), std::min(low.y, p.y), 0.0};
        high = {std::max(high.x, p.x), std::max(high.y, p.y), 0.0};
    }
    // The point next to the middle of each square of a grid, whose squares grow until few enough are left
    const double wide = high.x - low.x;
    const double deep = high.y - low.y;
    for (double cell = std::max(std::sqrt(wide * deep / static_cast<double>(most)), std::max(wide, deep) / static_cast<double>(most));; cell *= 1.05) {
        std::map<std::pair<double, double>, std::pair<double, Vec3>> kept;
        for (const auto& p : all) {
            const double i = std::round((p.x - low.x) / cell); // Around the lines of the grid, so that the border stays
            const double k = std::round((p.y - low.y) / cell);
            const double far = std::hypot(p.x - low.x - i * cell, p.y - low.y - k * cell);
            const auto [at, isNew] = kept.try_emplace({i, k}, far, p);
            if (!isNew && far < at->second.first) {
                at->second = {far, p};
            }
        }
        if (kept.size() <= most) {
            std::vector<Vec3> out;
            std::transform(kept.begin(), kept.end(), std::back_inserter(out), [](const auto& each) { return each.second.second; });
            return out;
        }
    }
}

} // namespace spark3d::bim
