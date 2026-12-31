#include "part_rays.hpp"

#include "outline.hpp"
#include "spark3d/bim/element_shape.hpp"
#include "spark3d/bim/part_form.hpp"

#include <algorithm>
#include <cmath>
#include <tuple>
#include <unordered_map>
#include <utility>

namespace spark3d::bim {

namespace {

constexpr double kEndless = 1e6;

bool IsShell(IfcElementType type) {
    switch (type) {
    case IfcElementType::Wall:
    case IfcElementType::Slab:
    case IfcElementType::Roof:
    case IfcElementType::Ceiling:
    case IfcElementType::Door:
    case IfcElementType::Window:
    case IfcElementType::CurtainWall:
        return true;
    default:
        return false;
    }
}

/// The hole that a door or a window makes, through the whole wall
Aabb3 HoleOf(const Aabb3& wall, Aabb3 opening) {
    if (wall.SizeX() >= wall.SizeY()) {
        opening.min.y = wall.min.y;
        opening.max.y = wall.max.y;
    } else {
        opening.min.x = wall.min.x;
        opening.max.x = wall.max.x;
    }
    return opening;
}

Vec3 Minus(const Vec3& a, const Vec3& b) {
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}
Vec3 Cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
double Dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

struct Hit {
    double at = 0.0;
    double slant = 1.0;
};

/// The first and the last place where the line meets the sides of a part. False when it misses it.
bool HitsOn(const ElementMesh& mesh, const BoxTree& triangles, const Vec3& start, const Vec3& way, Hit& first, Hit& last) {
    int count = 0;
    triangles.Along(start, way, kEndless, [&](std::size_t i) {
        const auto& t = mesh.triangles[i];
        const Vec3& a = mesh.points[t[0]];
        const Vec3 u = Minus(mesh.points[t[1]], a);
        const Vec3 v = Minus(mesh.points[t[2]], a);
        const Vec3 p = Cross(way, v);
        const double turn = Dot(u, p);
        const Vec3 normal = Cross(u, v);
        const double size = std::sqrt(Dot(normal, normal));
        if (std::abs(turn) < 1e-9 * size || size <= 0.0) {
            return;
        }
        const Vec3 s = Minus(start, a);
        const double g = Dot(s, p) / turn;
        const Vec3 q = Cross(s, u);
        const double h = Dot(way, q) / turn;
        if (g >= -1e-9 && h >= -1e-9 && g + h <= 1.0 + 1e-9) {
            const Hit hit{Dot(v, q) / turn, size / std::abs(Dot(normal, way))};
            first = count == 0 || hit.at < first.at ? hit : first;
            last = count == 0 || hit.at > last.at ? hit : last;
            ++count;
        }
    });
    return count >= 2;
}

BoxTree TreeOf(const ElementMesh& mesh) {
    std::vector<Aabb3> boxes;
    boxes.reserve(mesh.triangles.size());
    for (const auto& t : mesh.triangles) {
        const auto [a, b, c] = std::tie(mesh.points[t[0]], mesh.points[t[1]], mesh.points[t[2]]);
        boxes.push_back({{std::min({a.x, b.x, c.x}), std::min({a.y, b.y, c.y}), std::min({a.z, b.z, c.z})}, {std::max({a.x, b.x, c.x}), std::max({a.y, b.y, c.y}), std::max({a.z, b.z, c.z})}});
    }
    return BoxTree(boxes);
}

} // namespace

PartRays::PartRays(const IfcDocument& building) {
    std::unordered_map<std::string, std::size_t> places;
    const auto& parts = building.Elements();
    for (std::size_t i = 0; i < parts.size(); ++i) {
        places[parts[i].globalId] = i;
    }
    std::unordered_map<std::size_t, std::vector<Aabb3>> holes;
    for (const auto& part : parts) {
        const auto host = part.phase == BimPhase::Demolished ? places.end() : places.find(part.hostGlobalId);
        if (host != places.end() && !parts[host->second].shape) {
            holes[host->second].push_back(HoleOf(parts[host->second].bounds, part.bounds));
        }
    }
    for (std::size_t i = 0; i < parts.size(); ++i) {
        if (IsShell(parts[i].type) && parts[i].phase != BimPhase::Demolished) {
            const auto host = places.find(parts[i].hostGlobalId);
            auto mesh = ShapeOf(parts[i]);
            auto triangles = TreeOf(mesh);
            bodies_.push_back({i, parts[i].bounds, std::move(mesh), std::move(triangles), host == places.end() ? i : host->second, holes[i]});
        }
    }
    std::vector<Aabb3> boxes;
    boxes.reserve(bodies_.size());
    for (const auto& body : bodies_) {
        boxes.push_back(body.box);
    }
    tree_ = BoxTree(boxes);
}

std::vector<PartRays::Crossing> PartRays::Along(const Vec3& start, const Vec3& way, double length) const {
    std::vector<Crossing> out;
    std::vector<std::pair<std::size_t, double>> openings; // Walls, and where the line meets their opening
    tree_.Along(start, way, length, [&](std::size_t i) {
        const auto& body = bodies_[i];
        Hit first;
        Hit last;
        if (!Inside(body.box, start, way, length) || !HitsOn(body.mesh, body.triangles, start, way, first, last) || last.at <= 1e-6 || first.at > length) {
            return;
        }
        Crossing met{body.part, first.at, last.at, last.slant};
        for (const auto& hole : body.holes) {
            if (const auto open = Inside(hole, start, way, length)) {
                met.from = open->first <= met.from + 1e-6 ? std::max(met.from, open->second) : met.from;
                met.to = open->second >= met.to - 1e-6 ? std::min(met.to, open->first) : met.to;
            }
        }
        if (met.to <= met.from + 1e-6) {
            return;
        }
        out.push_back(met);
        if (body.host != body.part) {
            openings.emplace_back(body.host, first.at);
        }
    });
    // Meshes of some files have no holes for their windows. A wall with a hole is only met later, in the side of the hole.
    std::erase_if(out, [&](const Crossing& each) {
        return std::any_of(openings.begin(), openings.end(), [&](const auto& opening) { return opening.first == each.part && each.from <= opening.second + 1e-6 && each.to > opening.second + 1e-6; });
    });
    std::sort(out.begin(), out.end(), [](const Crossing& a, const Crossing& b) { return a.from < b.from; });
    return out;
}

RoomSpace::RoomSpace(const IfcElement& room) : bottom_(room.bounds.min.z), top_(room.bounds.max.z) {
    if (const auto form = FormOf(room); form && !form->outline.empty()) {
        edges_ = form->outline;
    } else if (const auto loops = room.shape ? SectionOf(*room.shape, 2, (bottom_ + top_) * 0.5) : std::vector<Loop>{}; !loops.empty()) {
        for (const auto& loop : loops) {
            auto& edge = edges_.emplace_back();
            for (const auto& p : loop) {
                edge.push_back({p.x, p.y, 0.0});
            }
        }
    } else {
        const auto& b = room.bounds;
        edges_ = {{{b.min.x, b.min.y, 0.0}, {b.max.x, b.min.y, 0.0}, {b.max.x, b.max.y, 0.0}, {b.min.x, b.max.y, 0.0}}};
    }
}

bool RoomSpace::HasBelow(double x, double y) const {
    bool isIn = false;
    for (const auto& edge : edges_) {
        for (std::size_t i = 0, j = edge.size() - 1; i < edge.size(); j = i++) {
            const Vec3& a = edge[i];
            const Vec3& b = edge[j];
            if ((a.y > y) != (b.y > y) && x < (b.x - a.x) * (y - a.y) / (b.y - a.y) + a.x) {
                isIn = !isIn;
            }
        }
    }
    return isIn;
}

double RoomSpace::Area() const {
    double out = 0.0;
    for (std::size_t i = 0; i < edges_.size(); ++i) {
        double twice = 0.0;
        for (std::size_t k = 0; k < edges_[i].size(); ++k) {
            const Vec3& a = edges_[i][k];
            const Vec3& b = edges_[i][(k + 1) % edges_[i].size()];
            twice += a.x * b.y - b.x * a.y;
        }
        out += (i == 0 ? 0.5 : -0.5) * std::abs(twice); // The others are holes.
    }
    return std::max(0.0, out);
}

bool RoomSpace::Has(const Vec3& p) const {
    return p.z > bottom_ && p.z < top_ && HasBelow(p.x, p.y);
}

} // namespace spark3d::bim
