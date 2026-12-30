#include "spark3d/simulation/body_cut.hpp"

#include "vec.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <utility>

namespace spark3d::simulation {

namespace {

class Cutter {
public:
    Cutter(const meshing::VolumeMesh& mesh, const CutPlane& plane)
        : mesh_(mesh),
          plane_(plane),
          own_(mesh.nodes.size(), -1),
          height_(mesh.nodes.size()) {
        for (std::size_t i = 0; i < mesh.nodes.size(); ++i) {
            height_[i] = Dot(mesh.nodes[i], plane.normal) - plane.offset;
        }
    }

    /// Keeps the part of a triangle of the surface that is below the plane.
    void AddOutside(const std::array<int, 3>& t) {
        std::vector<int> corners;
        for (std::size_t i = 0; i < 3; ++i) {
            const int from = t[i];
            const int to = t[(i + 1) % 3];
            if (Below(from)) {
                corners.push_back(Node(from));
            }
            if (Below(from) != Below(to)) {
                corners.push_back(Between(from, to));
            }
        }
        for (std::size_t i = 2; i < corners.size(); ++i) {
            cut_.outside.push_back({corners[0], corners[i - 1], corners[i]});
        }
    }

    /// Adds the triangle or the four corners in which the plane cuts a tetrahedron.
    void AddInside(const std::array<int, 4>& e) {
        std::vector<int> below;
        std::vector<int> above;
        for (const int n : e) {
            (Below(n) ? below : above).push_back(n);
        }
        if (below.empty() || above.empty()) {
            return;
        }
        if (below.size() == 2) {
            const int a = Between(below[0], above[0]);
            const int b = Between(below[0], above[1]);
            const int c = Between(below[1], above[1]);
            const int d = Between(below[1], above[0]);
            Facing({a, b, c});
            Facing({a, c, d});
            return;
        }
        const auto& alone = below.size() == 1 ? below : above;
        const auto& others = below.size() == 1 ? above : below;
        Facing({Between(alone[0], others[0]), Between(alone[0], others[1]), Between(alone[0], others[2])});
    }

    [[nodiscard]] bool Crosses(const meshing::VolumeMesh::Tetrahedron& e) const {
        const bool first = Below(e[0]);
        return std::any_of(e.begin(), e.end(), [&](int n) { return Below(n) != first; });
    }

    [[nodiscard]] BodyCut Take() { return std::move(cut_); }

private:
    [[nodiscard]] bool Below(int node) const { return height_[static_cast<std::size_t>(node)] <= 0.0; }

    int Node(int node) {
        int& place = own_[static_cast<std::size_t>(node)];
        if (place < 0) {
            place = static_cast<int>(cut_.points.size());
            cut_.points.push_back({node, node, 0.0});
        }
        return place;
    }

    int Between(int from, int to) {
        const auto key = std::minmax(from, to);
        const auto [it, isNew] = crossed_.try_emplace(key, static_cast<int>(cut_.points.size()));
        if (isNew) {
            const double a = height_[static_cast<std::size_t>(key.first)];
            const double b = height_[static_cast<std::size_t>(key.second)];
            cut_.points.push_back({key.first, key.second, a / (a - b)});
        }
        return it->second;
    }

    [[nodiscard]] Vec3 PlaceOf(int point) const {
        const auto& p = cut_.points[static_cast<std::size_t>(point)];
        return Plus(Times(mesh_.nodes[static_cast<std::size_t>(p.a)], 1.0 - p.t), Times(mesh_.nodes[static_cast<std::size_t>(p.b)], p.t));
    }

    void Facing(std::array<int, 3> t) {
        if (Dot(Cross(Minus(PlaceOf(t[1]), PlaceOf(t[0])), Minus(PlaceOf(t[2]), PlaceOf(t[0]))), plane_.normal) < 0.0) {
            std::swap(t[1], t[2]);
        }
        cut_.inside.push_back(t);
    }

    const meshing::VolumeMesh& mesh_;
    const CutPlane& plane_;
    std::vector<int> own_; // The place of each node among the points, or -1
    std::vector<double> height_;
    std::map<std::pair<int, int>, int> crossed_;
    BodyCut cut_;
};

} // namespace

std::vector<double> BodyCut::Values(const std::vector<double>& ofNodes) const {
    std::vector<double> out;
    out.reserve(points.size());
    for (const auto& p : points) {
        out.push_back((1.0 - p.t) * ofNodes.at(static_cast<std::size_t>(p.a)) + p.t * ofNodes.at(static_cast<std::size_t>(p.b)));
    }
    return out;
}

std::vector<Vec3> BodyCut::Places(const std::vector<Vec3>& ofNodes) const {
    std::vector<Vec3> out;
    out.reserve(points.size());
    for (const auto& p : points) {
        out.push_back(Plus(Times(ofNodes.at(static_cast<std::size_t>(p.a)), 1.0 - p.t), Times(ofNodes.at(static_cast<std::size_t>(p.b)), p.t)));
    }
    return out;
}

BodyCut CutBodies(const StudyResult& result, std::string_view bodyId, const CutPlane& plane) {
    const auto& mesh = result.mesh;
    MeshPart::Range faces{0, mesh.faces.size()};
    MeshPart::Range elements{0, mesh.elements.size()};
    if (const auto part = std::ranges::find(result.parts, bodyId, &MeshPart::bodyId); !bodyId.empty() && part != result.parts.end()) {
        faces = part->faces;
        elements = part->elements;
    }
    Cutter cutter(mesh, plane);
    for (std::size_t f = faces.begin; f < faces.end; ++f) {
        for (const auto& t : mesh.faces[f].triangles) {
            cutter.AddOutside({t[0], t[3], t[5]});
            cutter.AddOutside({t[3], t[1], t[4]});
            cutter.AddOutside({t[5], t[4], t[2]});
            cutter.AddOutside({t[3], t[4], t[5]});
        }
    }
    for (std::size_t i = elements.begin; i < elements.end; ++i) {
        const auto& e = mesh.elements[i];
        if (!cutter.Crosses(e)) {
            continue;
        }
        // The nodes in the middle of the edges divide it: four corners, and the eight-sided rest in four.
        for (const auto& [a, b, c, d] : {std::array{0, 4, 6, 7}, std::array{4, 1, 5, 8}, std::array{6, 5, 2, 9}, std::array{7, 8, 9, 3},
                                         std::array{4, 9, 6, 7}, std::array{4, 9, 7, 8}, std::array{4, 9, 8, 5}, std::array{4, 9, 5, 6}}) {
            const auto n = [&e](int k) { return e[static_cast<std::size_t>(k)]; };
            cutter.AddInside({n(a), n(b), n(c), n(d)});
        }
    }
    return cutter.Take();
}

std::optional<LineHit> FirstHit(const std::vector<Vec3>& points, const std::vector<std::array<int, 3>>& triangles, const Vec3& from,
                                const Vec3& direction) {
    std::optional<LineHit> best;
    for (const auto& t : triangles) {
        const Vec3& a = points[static_cast<std::size_t>(t[0])];
        const Vec3 ab = Minus(points[static_cast<std::size_t>(t[1])], a);
        const Vec3 ac = Minus(points[static_cast<std::size_t>(t[2])], a);
        const Vec3 p = Cross(direction, ac);
        const double turn = Dot(ab, p);
        if (std::abs(turn) < 1.0e-14 * Length(ab) * Length(ac) * Length(direction)) {
            continue; // Seen from its edge
        }
        const Vec3 s = Minus(from, a);
        const double u = Dot(s, p) / turn;
        const Vec3 q = Cross(s, ab);
        const double v = Dot(direction, q) / turn;
        const double distance = Dot(ac, q) / turn;
        if (u < -1.0e-9 || v < -1.0e-9 || u + v > 1.0 + 1.0e-9 || distance <= 0.0 || (best && distance >= best->distance)) {
            continue;
        }
        best = LineHit{t, {1.0 - u - v, u, v}, distance};
    }
    return best;
}

} // namespace spark3d::simulation
