#include "impact_parts.hpp"
#include "in_parallel.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

// What touches what: the floor, the parts, and parts that are joined.
namespace spark3d::simulation::impacts {

namespace {

constexpr double kMmPerM = 1000.0;
constexpr double kContact = 0.2;          // Stiffness of contacts, compared with the stiffest that a step allows
constexpr double kStick = 0.2;            // How fast friction stops a node, per step
constexpr double kMostNear = 100.0;       // Boxes of the space that a triangle reaches into, on average

} // namespace

void Impact::FindSurface() {
    std::vector<bool> seen(mesh_.nodes.size(), false);
    for (std::size_t p = 0; p < in_.parts.size(); ++p) {
        for (std::size_t f = in_.parts[p].faces.begin; f < in_.parts[p].faces.end; ++f) {
            for (const auto& t : mesh_.faces[f].triangles) {
                for (const auto& c : {std::array{0, 3, 5}, std::array{3, 1, 4}, std::array{5, 4, 2}, std::array{3, 4, 5}}) {
                    triangles_.push_back({{t[Index(c[0])], t[Index(c[1])], t[Index(c[2])]}, p});
                }
                for (const int n : t) {
                    if (!seen[Index(n)]) {
                        seen[Index(n)] = true;
                        surface_.push_back(n);
                    }
                }
            }
        }
    }
}

void Impact::FindMoving() {
    const auto& loads = study_.loads;
    const auto speed = std::ranges::find_if(loads, [](const Load& l) { return l.kind == LoadKind::Speed; });
    way_ = Unit(speed->direction);
    speed_ = std::abs(speed->magnitude) * kMmPerM;
    way_ = Times(way_, speed->magnitude < 0.0 ? -1.0 : 1.0);
    floor_ = speed->hitsFloor;
    friction_ = speed->friction;
    moves_.assign(in_.parts.size(), false);
    for (std::size_t p = 0; p < in_.parts.size(); ++p) {
        moves_[p] = floor_ || speed->bodyId.empty() || in_.parts[p].bodyId == speed->bodyId;
    }
    for (std::size_t round = 0; round < in_.parts.size(); ++round) {
        for (const auto& pair : in_.deck.pairs) {
            if (!pair.solved && pair.kind != ContactKind::None && moves_[pair.follower] != moves_[pair.leader]) {
                moves_[pair.follower] = moves_[pair.leader] = true;
            }
        }
    }
}

bool Impact::Meet(std::size_t a, std::size_t b) const {
    if (a == b || ContactBetween(study_, a, b).kind == ContactKind::None) {
        return false;
    }
    return std::ranges::none_of(in_.deck.pairs, [&](const Deck::Pair& p) {
        return !p.solved && ((p.follower == a && p.leader == b) || (p.follower == b && p.leader == a));
    });
}

std::string Impact::MoveTogether() {
    if (floor_) {
        level_ = std::numeric_limits<double>::lowest();
        for (const int n : surface_) {
            level_ = std::max(level_, Dot(mesh_.nodes[Index(n)], way_));
        }
        return {};
    }
    const bool all = std::ranges::all_of(moves_, [](bool m) { return m; });
    if (all) {
        if (in_.deck.held.empty()) {
            return "Nothing is in the way of the part. Let it hit a floor, hold some of its faces, or add the part that it hits to the study";
        }
        return {}; // The supports stop the part.
    }
    double gap = std::numeric_limits<double>::max();
    const auto look = [&](bool movingNodes) {
        const Vec3 d = movingNodes ? way_ : Times(way_, -1.0);
        // Seen along the way, so that a node only looks at triangles around it
        const Vec3 u = Unit(std::abs(d.x) < 0.7 ? Cross(d, {1, 0, 0}) : Cross(d, {0, 1, 0}));
        const Vec3 v = Cross(d, u);
        std::vector<double> best(surface_.size(), std::numeric_limits<double>::max());
        struct Flat {
            std::array<std::array<double, 3>, 3> at;
            std::array<double, 4> box;
        };
        std::vector<Flat> flats;
        std::vector<std::size_t> parts;
        for (const auto& t : triangles_) {
            if (moves_[t.part] == movingNodes) {
                continue;
            }
            Flat flat{};
            flat.box = {1.0e300, -1.0e300, 1.0e300, -1.0e300};
            for (std::size_t c = 0; c < 3; ++c) {
                const Vec3& p = mesh_.nodes[Index(t.nodes[c])];
                flat.at[c] = {Dot(p, u), Dot(p, v), Dot(p, d)};
                flat.box = {std::min(flat.box[0], flat.at[c][0]), std::max(flat.box[1], flat.at[c][0]), std::min(flat.box[2], flat.at[c][1]),
                            std::max(flat.box[3], flat.at[c][1])};
            }
            flats.push_back(flat);
            parts.push_back(t.part);
        }
        ForAll<16>(surface_.size(), [&](std::size_t i) {
            const std::size_t part = PartOfNode(surface_[i]);
            if (moves_[part] != movingNodes) {
                return;
            }
            const Vec3& p = mesh_.nodes[Index(surface_[i])];
            const double x = Dot(p, u);
            const double y = Dot(p, v);
            const double z = Dot(p, d);
            for (std::size_t k = 0; k < flats.size(); ++k) {
                const auto& f = flats[k];
                if (x < f.box[0] || x > f.box[1] || y < f.box[2] || y > f.box[3] || !Meet(part, parts[k])) {
                    continue;
                }
                const auto& [a, b, c] = f.at;
                const double area = (b[0] - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (b[1] - a[1]);
                if (area == 0.0) {
                    continue;
                }
                const double s = ((x - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (y - a[1])) / area;
                const double t = ((b[0] - a[0]) * (y - a[1]) - (x - a[0]) * (b[1] - a[1])) / area;
                const double off = a[2] + s * (b[2] - a[2]) + t * (c[2] - a[2]) - z;
                if (s >= 0.0 && t >= 0.0 && s + t <= 1.0 && off > -kOverlap) {
                    best[i] = std::min(best[i], std::max(off, 0.0));
                }
            }
        });
        for (const double b : best) {
            gap = std::min(gap, b);
        }
    };
    look(true);
    look(false);
    if (gap == std::numeric_limits<double>::max()) {
        return "The moving part does not hit anything on its way. Turn the direction around, or let it hit a floor";
    }
    for (std::size_t p = 0; p < in_.parts.size(); ++p) {
        for (std::size_t n = in_.parts[p].nodes.begin; moves_[p] && n < in_.parts[p].nodes.end; ++n) {
            mesh_.nodes[n] = Plus(mesh_.nodes[n], Times(way_, gap));
        }
    }
    return {};
}

void Impact::HitFloor() {
    for (const int n : surface_) {
        const double depth = Dot(At(n), way_) - level_;
        if (depth <= 0.0) {
            continue;
        }
        const double mass = mass_[Index(n)];
        const double press = kContact * mass / (step_ * step_) * depth;
        Vec3 along = Minus(speeds_[Index(n)], Times(way_, Dot(speeds_[Index(n)], way_)));
        const double stop = kStick * mass / step_ * Length(along);
        const double rub = std::min(friction_ * press, stop);
        const Vec3 f = Minus(Times(way_, -press), Times(Unit(along), rub));
        force_[Index(n)] = Plus(force_[Index(n)], f);
        touch_ = Plus(touch_, f);
    }
}

void Impact::FindNear() {
    const std::size_t count = in_.parts.size();
    if (meets_.empty()) {
        meets_.assign(count * count, false);
        for (std::size_t a = 0; a < count; ++a) {
            for (std::size_t b = 0; b < count; ++b) {
                meets_[a * count + b] = Meet(a, b);
            }
        }
        double sum = 0.0;
        for (const auto& t : triangles_) {
            sum += Length(Minus(At(t.nodes[1]), At(t.nodes[0])));
        }
        margin_ = 0.7 * sum / static_cast<double>(std::max<std::size_t>(triangles_.size(), 1));
    }
    near_.clear();
    listed_ = moved_;
    if (std::ranges::none_of(meets_, [](bool m) { return m; })) {
        return;
    }
    const double size = 2.5 * margin_;
    const auto cell = [size](double x) { return static_cast<std::int64_t>(std::floor(x / size)); };
    const auto key = [](std::int64_t x, std::int64_t y, std::int64_t z) {
        constexpr std::int64_t kRange = std::int64_t{1} << 20;
        return ((x + kRange / 2) * kRange + y + kRange / 2) * kRange + z + kRange / 2;
    };
    std::unordered_map<std::int64_t, std::vector<std::size_t>> cells;
    std::vector<std::array<Vec3, 2>> boxes(triangles_.size());
    double left = kMostNear * (static_cast<double>(triangles_.size()) + 1.0e4);
    for (std::size_t i = 0; i < triangles_.size(); ++i) {
        const auto& t = triangles_[i];
        const Vec3 a = At(t.nodes[0]);
        Vec3 low = a;
        Vec3 high = a;
        for (const int n : t.nodes) {
            const Vec3 p = At(n);
            low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
            high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
        }
        const Vec3 m{margin_, margin_, margin_};
        boxes[i] = {Minus(low, m), Plus(high, m)};
        const Vec3 span = Times(Minus(boxes[i][1], boxes[i][0]), 1.0 / size);
        left -= (span.x + 1.0) * (span.y + 1.0) * (span.z + 1.0);
        if (!(left > 0.0)) { // The triangles are torn apart, and would fill the memory.
            unstable_ = true;
            return;
        }
        for (auto x = cell(boxes[i][0].x); x <= cell(boxes[i][1].x); ++x) {
            for (auto y = cell(boxes[i][0].y); y <= cell(boxes[i][1].y); ++y) {
                for (auto z = cell(boxes[i][0].z); z <= cell(boxes[i][1].z); ++z) {
                    cells[key(x, y, z)].push_back(i);
                }
            }
        }
    }
    for (const int n : surface_) {
        const Vec3 p = At(n);
        const auto it = cells.find(key(cell(p.x), cell(p.y), cell(p.z)));
        if (it == cells.end()) {
            continue;
        }
        const std::size_t own = PartOfNode(n);
        Near entry{n, {}, 0.0};
        for (const auto i : it->second) {
            const auto& [low, high] = boxes[i];
            if (meets_[own * count + triangles_[i].part] && p.x >= low.x && p.y >= low.y && p.z >= low.z && p.x <= high.x && p.y <= high.y && p.z <= high.z) {
                entry.triangles.push_back(i);
            }
        }
        if (!entry.triangles.empty()) {
            entry.friction = ContactBetween(study_, own, triangles_[entry.triangles.front()].part).friction;
            near_.push_back(std::move(entry));
        }
    }
}

std::array<double, 3> Impact::Closest(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& p) {
    const Vec3 ab = Minus(b, a);
    const Vec3 ac = Minus(c, a);
    const auto edge = [&p](const Vec3& from, const Vec3& to) {
        const Vec3 d = Minus(to, from);
        return std::clamp(Dot(Minus(p, from), d) / std::max(Dot(d, d), 1.0e-300), 0.0, 1.0);
    };
    const Vec3 n = Cross(ab, ac);
    const double nn = std::max(Dot(n, n), 1.0e-300);
    const Vec3 ap = Minus(p, a);
    const double v = Dot(Cross(ap, ac), n) / nn;
    const double w = Dot(Cross(ab, ap), n) / nn;
    if (v >= 0.0 && w >= 0.0 && v + w <= 1.0) {
        return {1.0 - v - w, v, w};
    }
    const double s = edge(a, b);
    const double t = edge(b, c);
    const double u = edge(c, a);
    const std::array<std::array<double, 3>, 3> tries{{{1.0 - s, s, 0.0}, {0.0, 1.0 - t, t}, {u, 0.0, 1.0 - u}}};
    return *std::ranges::min_element(tries, {}, [&](const auto& l) {
        const Vec3 off = Minus(p, Plus(Plus(Times(a, l[0]), Times(b, l[1])), Times(c, l[2])));
        return Dot(off, off);
    });
}

Impact::Touch Impact::TouchOf(const Near& entry) const {
    const Vec3 p = At(entry.node);
    double nearest = std::numeric_limits<double>::max();
    Touch out;
    Vec3 off;
    for (const auto i : entry.triangles) {
        const auto& t = triangles_[i];
        const Vec3 a = At(t.nodes[0]);
        const Vec3 b = At(t.nodes[1]);
        const Vec3 c = At(t.nodes[2]);
        const auto l = Closest(a, b, c, p);
        const Vec3 d = Minus(p, Plus(Plus(Times(a, l[0]), Times(b, l[1])), Times(c, l[2])));
        const double distance = Length(d);
        const Vec3 normal = Unit(Cross(Minus(b, a), Minus(c, a)));
        if (distance < nearest - 1.0e-9) {
            nearest = distance;
            out = {0.0, normal, i, l};
            off = d;
        } else if (distance < nearest + 1.0e-9) {
            out.normal = Plus(out.normal, normal); // On an edge, the surfaces on both sides count.
        }
    }
    out.normal = Unit(out.normal);
    out.depth = nearest < margin_ ? -Dot(off, out.normal) : 0.0;
    return out;
}

void Impact::HitParts() {
    if (count_ % 10 == 0) {
        double most = 0.0;
        for (const int n : surface_) {
            most = std::max(most, Length(Minus(moved_[Index(n)], listed_.empty() ? Vec3{} : listed_[Index(n)])));
        }
        if (listed_.empty() || most > 0.35 * margin_) {
            FindNear();
        }
    }
    touches_.resize(near_.size());
    ForAll<kSome>(near_.size(), [this](std::size_t i) { touches_[i] = TouchOf(near_[i]); });
    for (std::size_t i = 0; i < near_.size(); ++i) {
        const auto& t = touches_[i];
        const auto node = Index(near_[i].node);
        if (count_ == 0) {
            overlap_[node] = std::max(0.0, t.depth); // Curved surfaces that are divided into flat triangles overlap a little.
        }
        const double depth = t.depth - overlap_[node];
        if (depth <= 0.0) {
            overlap_[node] = std::clamp(t.depth, 0.0, overlap_[node]);
            continue;
        }
        const auto& triangle = triangles_[t.triangle];
        double light = 1.0 / mass_[node];
        Vec3 speed = speeds_[node];
        for (std::size_t k = 0; k < 3; ++k) {
            const auto other = Index(triangle.nodes[k]);
            light += t.share[k] * t.share[k] / mass_[other];
            speed = Minus(speed, Times(speeds_[other], t.share[k]));
        }
        // Each side counts half, because the nodes of the other part look for this one too.
        const double mass = 0.5 / light;
        const double press = kContact * mass / (step_ * step_) * depth;
        const Vec3 along = Minus(speed, Times(t.normal, Dot(speed, t.normal)));
        const double rub = std::min(near_[i].friction * press, kStick * mass / step_ * Length(along));
        const Vec3 f = Minus(Times(t.normal, press), Times(Unit(along), rub));
        force_[node] = Plus(force_[node], f);
        for (std::size_t k = 0; k < 3; ++k) {
            force_[Index(triangle.nodes[k])] = Minus(force_[Index(triangle.nodes[k])], Times(f, t.share[k]));
        }
        const bool own = moves_[PartOfNode(near_[i].node)];
        if (own != moves_[triangle.part]) {
            touch_ = Plus(touch_, Times(f, own ? 1.0 : -1.0));
        }
    }
}

} // namespace spark3d::simulation::impacts
