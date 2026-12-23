#include "sketch_relations.hpp"

#include "sketch_geometry.hpp"
#include "sketch_solve.hpp"

#include <algorithm>
#include <cmath>
#include <set>
#include <utility>

namespace spark3d::sketch {

using document::SketchConstraint;
using document::SketchConstraintKind;
using document::SketchCurve;
using document::SketchData;

namespace {

constexpr double kStraight = 1.0e-4; // Radians that a drawn direction may be off
constexpr std::size_t kMostTries = 80;
constexpr std::size_t kMostCurves = 60; // That move together

class Finder {
public:
    Finder(const SketchData& sketch, int point) : sketch_(sketch) {
        double low = 0.0;
        double high = 0.0;
        for (const auto& p : sketch.points) {
            low = std::min({low, p.at.u, p.at.v});
            high = std::max({high, p.at.u, p.at.v});
        }
        close_ = std::max(1.0e-6, 1.0e-6 * (high - low));
        Follow(point);
    }

    /// What holds now, the plainest first, so that later ones often follow from earlier ones.
    std::vector<SketchConstraint> Run() {
        for (const auto& [a, b] : touching_) {
            Add(SketchConstraintKind::Coincident, {a, b}, {});
        }
        std::vector<const SketchCurve*> slanted;
        for (const auto* c : near_) {
            if (c->kind != SketchCurveKind::Line) {
                continue;
            }
            const Vec2 d = Direction(*c);
            if (std::abs(d.v) < kStraight) {
                Add(SketchConstraintKind::Horizontal, {}, {c->id});
            } else if (std::abs(d.u) < kStraight) {
                Add(SketchConstraintKind::Vertical, {}, {c->id});
            } else {
                slanted.push_back(c);
            }
        }
        for (std::size_t i = 0; i < near_.size(); ++i) {
            for (const auto& other : sketch_.curves) {
                const bool isLater = std::find(near_.begin(), near_.begin() + static_cast<std::ptrdiff_t>(i) + 1, &other) == near_.begin() + static_cast<std::ptrdiff_t>(i) + 1;
                if (isLater && Touches(*near_[i], other)) {
                    Add(SketchConstraintKind::Tangent, {}, {near_[i]->id, other.id});
                }
            }
        }
        for (std::size_t i = 0; i < slanted.size(); ++i) {
            for (std::size_t j = i + 1; j < slanted.size(); ++j) {
                const Vec2 a = Direction(*slanted[i]);
                const Vec2 b = Direction(*slanted[j]);
                if (std::abs(a.u * b.v - a.v * b.u) < kStraight) {
                    Add(SketchConstraintKind::Parallel, {}, {slanted[i]->id, slanted[j]->id});
                } else if (std::abs(a.u * b.u + a.v * b.v) < kStraight) {
                    Add(SketchConstraintKind::Perpendicular, {}, {slanted[i]->id, slanted[j]->id});
                }
            }
        }
        for (std::size_t i = 0; i < near_.size(); ++i) {
            for (const auto& other : sketch_.curves) {
                if (&other == near_[i] || !IsRound(*near_[i]) || !IsRound(other)) {
                    continue;
                }
                if (Distance(At(near_[i]->points[0]), At(other.points[0])) < close_) {
                    Add(SketchConstraintKind::Concentric, {}, {near_[i]->id, other.id});
                } else if (near_[i] < &other && std::abs(RadiusOf(*near_[i]) - RadiusOf(other)) < close_ && std::find(near_.begin(), near_.end(), &other) != near_.end()) {
                    Add(SketchConstraintKind::Equal, {}, {near_[i]->id, other.id});
                }
            }
        }
        return std::move(out_);
    }

private:
    [[nodiscard]] Vec2 At(int point) const { return document::FindPoint(sketch_, point)->at; }
    [[nodiscard]] static bool IsRound(const SketchCurve& c) { return c.kind == SketchCurveKind::Circle || c.kind == SketchCurveKind::Arc; }
    [[nodiscard]] double RadiusOf(const SketchCurve& c) const { return c.kind == SketchCurveKind::Circle ? c.radius : Distance(At(c.points[0]), At(c.points[1])); }
    [[nodiscard]] Vec2 Direction(const SketchCurve& line) const {
        const Vec2 a = At(line.points[0]);
        const Vec2 b = At(line.points[1]);
        const double length = std::max(Distance(a, b), 1.0e-12);
        return {(b.u - a.u) / length, (b.v - a.v) / length};
    }

    /// The curves that hang together with the point, over shared points and points in the same place.
    void Follow(int point) {
        std::vector<int> open{point};
        std::set<int> seen{point};
        while (!open.empty() && near_.size() < kMostCurves) {
            const int id = open.back();
            open.pop_back();
            for (const auto& other : sketch_.points) {
                if (other.id != id && Distance(other.at, At(id)) < close_ && IsEnd(other.id) && IsEnd(id)) {
                    if (id < other.id || !seen.contains(other.id)) {
                        touching_.insert({std::min(id, other.id), std::max(id, other.id)});
                    }
                    if (seen.insert(other.id).second) {
                        open.push_back(other.id);
                    }
                }
            }
            for (const auto& c : sketch_.curves) {
                if (std::find(c.points.begin(), c.points.end(), id) == c.points.end() || std::find(near_.begin(), near_.end(), &c) != near_.end()) {
                    continue;
                }
                near_.push_back(&c);
                for (const int next : c.points) {
                    if (seen.insert(next).second) {
                        open.push_back(next);
                    }
                }
            }
        }
    }
    /// Centers do not join curves. That is what Concentric is for.
    [[nodiscard]] bool IsEnd(int point) const {
        return std::any_of(sketch_.curves.begin(), sketch_.curves.end(), [point](const auto& c) {
            const auto first = c.points.begin() + (IsRound(c) || c.kind == SketchCurveKind::Ellipse ? 1 : 0);
            return std::find(first, c.points.end(), point) != c.points.end();
        });
    }

    /// Whether two curves, at least one of them round, touch smoothly where they are.
    [[nodiscard]] bool Touches(const SketchCurve& a, const SketchCurve& b) const {
        if (a.kind == SketchCurveKind::Line && IsRound(b)) {
            return Touches(b, a);
        }
        if (!IsRound(a) || (!IsRound(b) && b.kind != SketchCurveKind::Line)) {
            return false;
        }
        const Vec2 center = At(a.points[0]);
        const double radius = RadiusOf(a);
        const auto shape = document::GeometryOf(sketch_, b);
        Vec2 touch{};
        if (b.kind == SketchCurveKind::Line) {
            const Vec2 from = At(b.points[0]);
            const Vec2 d = Direction(b);
            const double along = (center.u - from.u) * d.u + (center.v - from.v) * d.v;
            touch = {from.u + along * d.u, from.v + along * d.v};
            if (std::abs(Distance(touch, center) - radius) > close_) {
                return false;
            }
        } else {
            const Vec2 other = At(b.points[0]);
            const double gap = Distance(center, other);
            const double r = RadiusOf(b);
            if (gap < close_ || (std::abs(gap - radius - r) > close_ && std::abs(gap - std::abs(radius - r)) > close_)) {
                return false;
            }
            // Inside a larger circle, they touch on the side away from its center.
            const double way = gap < r && radius < r ? -1.0 : 1.0;
            touch = {center.u + way * radius * (other.u - center.u) / gap, center.v + way * radius * (other.v - center.v) / gap};
        }
        // On both of them, and not only on their extensions
        const double near = 100.0 * close_;
        return DistanceTo(shape, touch) < near && DistanceTo(document::GeometryOf(sketch_, a), touch) < near;
    }

    void Add(SketchConstraintKind kind, std::vector<int> points, std::vector<int> curves) {
        const bool isKnown = std::any_of(sketch_.constraints.begin(), sketch_.constraints.end(), [&](const SketchConstraint& c) {
            return c.kind == kind && std::is_permutation(c.points.begin(), c.points.end(), points.begin(), points.end()) &&
                   std::is_permutation(c.curves.begin(), c.curves.end(), curves.begin(), curves.end());
        });
        if (!isKnown) {
            SketchConstraint c;
            c.kind = kind;
            c.points = std::move(points);
            c.curves = std::move(curves);
            out_.push_back(std::move(c));
        }
    }

    const SketchData& sketch_;
    double close_ = 0.0;
    std::vector<const SketchCurve*> near_;
    std::set<std::pair<int, int>> touching_;
    std::vector<SketchConstraint> out_;
};

} // namespace

std::vector<SketchConstraint> FindRelations(const SketchData& sketch, int point) {
    auto candidates = Finder(sketch, point).Run();
    SketchData held = sketch;
    auto now = SolveSketch(held, {});
    std::vector<SketchConstraint> out;
    if (!now.Ok()) {
        return out;
    }
    std::size_t tries = 0;
    for (auto& candidate : candidates) {
        if (++tries > kMostTries || now.dof <= 0) {
            break;
        }
        // One that takes away no freedom follows from the others.
        SketchData trial = held;
        candidate.id = trial.nextId++;
        trial.constraints.push_back(candidate);
        if (const auto solved = SolveSketch(trial, {}); solved.Ok() && solved.dof < now.dof) {
            now = solved;
            held = std::move(trial);
            out.push_back(std::move(candidate));
        }
    }
    return out;
}

} // namespace spark3d::sketch
