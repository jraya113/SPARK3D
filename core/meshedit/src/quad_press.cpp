#include "quad_parts.hpp"
#include "vectors.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <numeric>
#include <tuple>
#include <utility>
#include <vector>

// Joins triangles to quads and smooths them.
namespace spark3d::meshedit::quad_mesh {

Press::Press(const Triangles& mesh, const std::vector<std::uint64_t>& edges, const Level& fields, double length)
    : length_(length), points_(fields.corner), weight_(mesh.points.size(), 1.0), place_(fields.place), normal_(fields.normal), corners_(mesh.corners), alive_(mesh.corners.size(), true), around_(mesh.points.size()), kept_(edges.begin(), edges.end()) {
    for (std::size_t t = 0; t < corners_.size(); ++t) {
        for (const auto corner : corners_[t]) {
            around_[corner].push_back(static_cast<Index>(t));
        }
    }
}

void Press::Run(const Level& fields) {
    std::vector<std::pair<double, std::uint64_t>> same;
    for (Index i = 0; i < fields.at.size(); ++i) {
        for (const auto& [j, weight] : fields.next[i]) {
            if (j < i) {
                continue;
            }
            const auto [mine, other] = Match(fields.across[i], fields.normal[i], fields.across[j], fields.normal[j]);
            const auto fit = Closest(fields, i, fields.corner[i], mine, j, other, length_);
            if (fit.a.column == fit.b.column && fit.a.row == fit.b.row) {
                same.emplace_back(fit.apart, EdgeKey(i, j));
            }
        }
    }
    std::sort(same.begin(), same.end());
    std::vector<Index> leads(points_.size());
    std::iota(leads.begin(), leads.end(), Index{0});
    const auto lead = [&](Index p) {
        while (leads[p] != p) {
            p = leads[p] = leads[leads[p]];
        }
        return p;
    };
    for (bool again = true; again;) {
        again = false;
        std::size_t left = 0;
        for (const auto& [apart, key] : same) {
            const Index a = lead(static_cast<Index>(key >> 32)), b = lead(static_cast<Index>(key & 0xffffffffu));
            if (a == b) {
                continue;
            }
            if (const auto gone = Join(a, b); gone != kNone) {
                leads[gone] = gone == a ? b : a;
                again = true;
            } else {
                same[left++] = {apart, key};
            }
        }
        same.resize(left);
    }
    for (int round = 0; round < 20 && JoinShort(); ++round) {
    }
    for (int round = 0; round < 10 && TurnFlat(); ++round) {
    }
    for (int round = 0; round < 5 && JoinShort(); ++round) {
    }
}

QuadNet Press::Take(const DistanceField& surface) {
    std::vector<int> number(points_.size(), -1);
    QuadNet net;
    std::vector<Place> place;
    for (std::size_t p = 0; p < points_.size(); ++p) {
        if (!around_[p].empty()) {
            number[p] = static_cast<int>(net.points.size());
            net.points.push_back(surface.NearestTo(points_[p]).point);
            place.push_back(place_[p]);
        }
    }
    const auto sides = Sides();
    // The side between two triangles goes when they make a good face with four corners.
    std::vector<std::tuple<double, Index, Index, std::uint64_t>> choices;
    for (const auto& [length, key] : sides) {
        const auto a = static_cast<Index>(key >> 32), b = static_cast<Index>(key & 0xffffffffu);
        Beside(a, b, beside_);
        if (kept_.count(key) > 0 || beside_.size() != 2) {
            continue;
        }
        const auto c = Third(beside_[0], a, b), d = Third(beside_[1], a, b);
        if (c != d) {
            choices.emplace_back(Bend({points_[a], points_[c], points_[b], points_[d]}), beside_[0], beside_[1], key);
        }
    }
    std::sort(choices.begin(), choices.end());
    std::vector<bool> used(corners_.size(), false);
    const auto merge = [&](double most) {
        for (const auto& [bend, first, second, key] : choices) {
            if (bend > most || used[first] || used[second]) {
                continue;
            }
            used[first] = used[second] = true;
            const auto a = static_cast<Index>(key >> 32), b = static_cast<Index>(key & 0xffffffffu);
            const auto& c = corners_[first];
            std::size_t at = 0; // Where the shared side starts in the first triangle
            while (!((c[at] == a || c[at] == b) && (c[(at + 1) % 3] == a || c[(at + 1) % 3] == b))) {
                ++at;
            }
            net.faces.push_back({number[c[at]], number[Third(second, a, b)], number[c[(at + 1) % 3]], number[c[(at + 2) % 3]]});
        }
    };
    merge(1.0);
    for (std::size_t t = 0; t < corners_.size(); ++t) {
        if (alive_[t] && !used[t]) {
            net.faces.push_back({number[corners_[t][0]], number[corners_[t][1]], number[corners_[t][2]]});
        }
    }
    for (const auto key : kept_) {
        const int a = number[key >> 32], b = number[key & 0xffffffffu];
        net.sharp.push_back({std::min(a, b), std::max(a, b)});
    }
    std::sort(net.sharp.begin(), net.sharp.end());
    DropDoubles(net, place);
    Even(net, place, surface);
    return net;
}

double Press::Bend(const std::array<Vec3, 4>& p) {
    const Vec3 normal = Unit(Cross(p[2] - p[0], p[3] - p[1]));
    double most = 0.0;
    for (std::size_t i = 0; i < 4; ++i) {
        const Vec3 in = Unit(p[(i + 3) % 4] - p[i]), out = Unit(p[(i + 1) % 4] - p[i]);
        most = std::max(most, Dot(Cross(out, in), normal) <= 0.0 ? 2.0 : std::abs(Dot(in, out)));
    }
    return most;
}

void Press::Beside(Index a, Index b, std::vector<Index>& out) const {
    out.clear();
    for (const auto t : around_[a]) {
        const auto& c = corners_[t];
        if (c[0] == b || c[1] == b || c[2] == b) {
            out.push_back(t);
        }
    }
}

Index Press::Third(Index t, Index a, Index b) const {
    const auto& c = corners_[t];
    return c[0] != a && c[0] != b ? c[0] : c[1] != a && c[1] != b ? c[1]
                                                                  : c[2];
}

void Press::Neighbors(Index p, std::vector<Index>& out) const {
    out.clear();
    for (const auto t : around_[p]) {
        for (const auto corner : corners_[t]) {
            if (corner != p) {
                out.push_back(corner);
            }
        }
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
}

void Press::Forget(Index point, Index triangle) {
    auto& list = around_[point];
    list.erase(std::remove(list.begin(), list.end(), triangle), list.end());
}

std::vector<std::pair<double, std::uint64_t>> Press::Sides() const {
    std::vector<std::pair<double, std::uint64_t>> sides;
    for (std::size_t t = 0; t < corners_.size(); ++t) {
        for (std::size_t i = 0; alive_[t] && i < 3; ++i) {
            const auto a = corners_[t][i], b = corners_[t][(i + 1) % 3];
            sides.emplace_back(Distance(points_[a], points_[b]), EdgeKey(a, b));
        }
    }
    std::sort(sides.begin(), sides.end());
    sides.erase(std::unique(sides.begin(), sides.end()), sides.end());
    return sides;
}

Index Press::Join(Index a, Index b) {
    Beside(a, b, beside_);
    if (beside_.empty()) {
        return kNone;
    }
    if (place_[a] > place_[b]) {
        std::swap(a, b); // `a` goes.
    }
    if (place_[a] == Place::Fixed || (place_[a] == Place::OnEdge && kept_.count(EdgeKey(a, b)) == 0)) {
        return kNone;
    }
    Neighbors(a, nearA_);
    Neighbors(b, nearB_);
    both_.clear();
    std::set_intersection(nearA_.begin(), nearA_.end(), nearB_.begin(), nearB_.end(), std::back_inserter(both_));
    if (both_.size() != beside_.size() || nearA_.size() + nearB_.size() < both_.size() + 5) {
        return kNone;
    }
    // Two pieces of an edge must not become one.
    for (const auto next : both_) {
        if (kept_.count(EdgeKey(a, next)) > 0 && kept_.count(EdgeKey(b, next)) > 0) {
            return kNone;
        }
    }
    for (const auto next : nearA_) {
        if (kept_.erase(EdgeKey(a, next)) > 0 && next != b) {
            kept_.insert(EdgeKey(b, next));
        }
    }
    if (place_[a] == place_[b]) {
        const double total = weight_[a] + weight_[b];
        points_[b] = (points_[a] * weight_[a] + points_[b] * weight_[b]) * (1.0 / total);
        weight_[b] = total;
        normal_[b] = Unit(normal_[a] + normal_[b]);
    }
    for (const auto t : beside_) {
        alive_[t] = false;
        for (const auto corner : corners_[t]) {
            if (corner != a) {
                Forget(corner, t);
            }
        }
    }
    for (const auto t : around_[a]) {
        if (alive_[t]) {
            std::replace(corners_[t].begin(), corners_[t].end(), a, b);
            around_[b].push_back(t);
        }
    }
    around_[a].clear();
    return a;
}

bool Press::JoinShort() {
    bool any = false;
    for (const auto& [length, key] : Sides()) {
        const auto a = static_cast<Index>(key >> 32), b = static_cast<Index>(key & 0xffffffffu);
        if (length > 0.5 * length_) {
            break;
        }
        if (Distance(points_[a], points_[b]) <= 0.5 * length_ && Join(a, b) != kNone) {
            any = true;
        }
    }
    return any;
}

bool Press::TurnFlat() {
    bool any = false;
    auto sides = Sides();
    for (auto side = sides.rbegin(); side != sides.rend(); ++side) {
        const auto a = static_cast<Index>(side->second >> 32), b = static_cast<Index>(side->second & 0xffffffffu);
        Beside(a, b, beside_);
        if (kept_.count(side->second) > 0 || beside_.size() != 2) {
            continue;
        }
        auto first = beside_[0], second = beside_[1];
        const auto runs = [&](Index t) {
            const auto& c = corners_[t];
            return (c[0] == a && c[1] == b) || (c[1] == a && c[2] == b) || (c[2] == a && c[0] == b);
        };
        if (!runs(first)) {
            std::swap(first, second);
        }
        const auto c = Third(first, a, b), d = Third(second, a, b);
        if (c == d) {
            continue;
        }
        Neighbors(c, nearA_);
        if (std::binary_search(nearA_.begin(), nearA_.end(), d)) {
            continue;
        }
        const auto worth = [&](Index p, Index q, Index r) {
            const Vec3 area = AreaVector(points_[p], points_[q], points_[r]);
            const double longest = std::max({Distance(points_[p], points_[q]), Distance(points_[q], points_[r]), Distance(points_[r], points_[p])});
            return Dot(area, Unit(normal_[p] + normal_[q] + normal_[r])) / std::max(longest * longest, 1.0e-300);
        };
        const double now = std::min(worth(a, b, c), worth(b, a, d)), then = std::min(worth(a, d, c), worth(d, b, c));
        // Both ways to divide a square are as good.
        if (now > 0.17 || then < now + 0.03) {
            continue;
        }
        corners_[first] = {a, d, c};
        corners_[second] = {d, b, c};
        Forget(b, first);
        Forget(a, second);
        around_[d].push_back(first);
        around_[c].push_back(second);
        any = true;
    }
    return any;
}

void Press::DropDoubles(QuadNet& net, std::vector<Place>& place) {
    for (bool again = true; again;) {
        again = false;
        std::vector<std::vector<std::size_t>> at(net.points.size());
        for (std::size_t f = 0; f < net.faces.size(); ++f) {
            for (const int p : net.faces[f]) {
                at[static_cast<std::size_t>(p)].push_back(f);
            }
        }
        std::vector<bool> touched(net.faces.size(), false), gone(net.faces.size(), false), loose(net.points.size(), false);
        for (std::size_t p = 0; p < at.size(); ++p) {
            if (at[p].size() != 2 || place[p] != Place::Free || touched[at[p][0]] || touched[at[p][1]]) {
                continue;
            }
            auto& first = net.faces[at[p][0]];
            auto& second = net.faces[at[p][1]];
            const auto turn = [&](std::vector<int>& face) {
                std::rotate(face.begin(), std::find(face.begin(), face.end(), static_cast<int>(p)), face.end());
            };
            turn(first);
            turn(second);
            // Around the point, each face ends where the other one begins.
            if (first.size() + second.size() < 7 || first[1] != second.back() || second[1] != first.back()) {
                continue;
            }
            std::vector<int> joined(first.begin() + 1, first.end());
            joined.insert(joined.end(), second.begin() + 2, second.end() - 1);
            auto sorted = joined;
            std::sort(sorted.begin(), sorted.end());
            if (std::adjacent_find(sorted.begin(), sorted.end()) != sorted.end()) {
                continue;
            }
            touched[at[p][0]] = touched[at[p][1]] = true;
            first = joined;
            gone[at[p][1]] = true;
            loose[p] = again = true;
        }
        if (!again) {
            return;
        }
        std::vector<std::vector<int>> faces;
        for (std::size_t f = 0; f < net.faces.size(); ++f) {
            if (!gone[f]) {
                faces.push_back(std::move(net.faces[f]));
            }
        }
        net.faces = std::move(faces);
        std::vector<int> number(net.points.size());
        std::size_t kept = 0;
        for (std::size_t p = 0; p < net.points.size(); ++p) {
            number[p] = static_cast<int>(kept);
            if (!loose[p]) {
                net.points[kept] = net.points[p];
                place[kept++] = place[p];
            }
        }
        net.points.resize(kept);
        place.resize(kept);
        for (auto& face : net.faces) {
            for (int& p : face) {
                p = number[static_cast<std::size_t>(p)];
            }
        }
        for (auto& edge : net.sharp) {
            edge = {number[static_cast<std::size_t>(edge[0])], number[static_cast<std::size_t>(edge[1])]};
        }
    }
}

void Press::Even(QuadNet& net, const std::vector<Place>& place, const DistanceField& surface) {
    std::vector<std::vector<std::size_t>> next(net.points.size());
    for (const auto& face : net.faces) {
        for (std::size_t i = 0; i < face.size(); ++i) {
            const auto a = static_cast<std::size_t>(face[i]), b = static_cast<std::size_t>(face[(i + 1) % face.size()]);
            next[a].push_back(b);
            next[b].push_back(a);
        }
    }
    for (int round = 0; round < 6; ++round) {
        const auto before = net.points;
        for (std::size_t p = 0; p < before.size(); ++p) {
            if (place[p] != Place::Free || next[p].empty()) {
                continue;
            }
            Vec3 sum{};
            for (const auto q : next[p]) {
                sum = sum + before[q];
            }
            const Vec3 middle = sum * (1.0 / static_cast<double>(next[p].size()));
            net.points[p] = surface.NearestTo((before[p] + middle) * 0.5).point;
        }
    }
}

} // namespace spark3d::meshedit::quad_mesh
