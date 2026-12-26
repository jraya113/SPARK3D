#include "spark3d/sketch/sketch_freedom.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <numeric>
#include <utility>
#include <vector>

namespace spark3d::sketch {

namespace {

using document::SketchConstraint;
using document::SketchConstraintKind;
using document::SketchCurve;
using document::SketchData;
using kernel::SketchCurveKind;
using kernel::Vec2;

constexpr double kStep = 1.0e-4;      // Of the size of what a constraint holds
constexpr double kNothing = 1.0e-6;   // Of a slope of 1
constexpr std::size_t kTooMany = 600; // Unknowns that hang together. More would take too long.

using Row = std::vector<std::pair<std::size_t, double>>; // Unknowns with their slopes

Vec2 Minus(const Vec2& a, const Vec2& b) {
    return {a.u - b.u, a.v - b.v};
}
double Dot(const Vec2& a, const Vec2& b) {
    return a.u * b.u + a.v * b.v;
}
double Cross(const Vec2& a, const Vec2& b) {
    return a.u * b.v - a.v * b.u;
}
double Length(const Vec2& a) {
    return std::hypot(a.u, a.v);
}

/// The unknowns of a sketch and the slopes of its constraints: how much each one is hurt when an
/// unknown changes. What no combination of constraints holds can move.
class Slopes {
public:
    explicit Slopes(const SketchData& sketch) : sketch_(sketch) {
        for (const auto& p : sketch.points) {
            places_[p.id] = p.at;
            if (!p.fixed) {
                points_[p.id] = values_.size();
                values_.push_back(p.at.u);
                values_.push_back(p.at.v);
            }
        }
        for (const auto& c : sketch.curves) {
            if (c.kind == SketchCurveKind::Circle && !c.fixed) {
                radii_[c.id] = values_.size();
                values_.push_back(c.radius);
            }
        }
        for (const auto& c : sketch.curves) {
            if (c.kind == SketchCurveKind::Arc && !c.fixed) {
                Hold(c.points, {}, [this, &c]() { return Length(Minus(At(c.points[0]), At(c.points[1]))) - Length(Minus(At(c.points[0]), At(c.points[2]))); });
            }
        }
        for (const auto& c : sketch.constraints) {
            if (!c.driven) {
                Add(c);
            }
        }
    }

    [[nodiscard]] SketchFreedom Result() const {
        SketchFreedom out;
        const std::vector<bool> isFree = FreeUnknowns(out);
        for (const auto& [id, at] : points_) {
            if (isFree[at] || isFree[at + 1]) {
                out.points.insert(id);
            }
        }
        for (const auto& c : sketch_.curves) {
            const auto radius = radii_.find(c.id);
            if ((radius != radii_.end() && isFree[radius->second]) ||
                std::any_of(c.points.begin(), c.points.end(), [&](int id) { return out.points.contains(id); })) {
                out.curves.insert(c.id);
            }
        }
        return out;
    }

private:
    [[nodiscard]] const SketchCurve& Curve(int id) const { return *document::FindCurve(sketch_, id); }
    [[nodiscard]] Vec2 At(int id) const {
        const auto found = points_.find(id);
        return found == points_.end() ? places_.at(id) : Vec2{values_[found->second], values_[found->second + 1]};
    }
    [[nodiscard]] double Radius(const SketchCurve& c) const {
        if (c.kind != SketchCurveKind::Circle) {
            return Length(Minus(At(c.points[0]), At(c.points[1])));
        }
        const auto found = radii_.find(c.id);
        return found == radii_.end() ? c.radius : values_[found->second];
    }
    [[nodiscard]] Vec2 Along(const SketchCurve& line) const { return Minus(At(line.points[1]), At(line.points[0])); }
    [[nodiscard]] Vec2 Unit(const SketchCurve& line) const {
        const Vec2 way = Along(line);
        const double length = std::max(Length(way), 1.0e-12);
        return {way.u / length, way.v / length};
    }
    /// The distance from a line, with a sign for the side.
    [[nodiscard]] double Off(const Vec2& p, const SketchCurve& line) const { return Cross(Unit(line), Minus(p, At(line.points[0]))); }

    /// Adds a condition that must stay zero. It depends on these points, and on these curves with their points.
    void Hold(std::vector<int> points, const std::vector<int>& curves, const std::function<double()>& error) {
        std::vector<std::size_t> unknowns;
        for (const int id : curves) {
            const auto& c = Curve(id);
            points.insert(points.end(), c.points.begin(), c.points.end());
            if (const auto radius = radii_.find(id); radius != radii_.end()) {
                unknowns.push_back(radius->second);
            }
        }
        std::sort(points.begin(), points.end());
        points.erase(std::unique(points.begin(), points.end()), points.end());
        double size = 0.0;
        for (const int id : points) {
            size = std::max(size, Length(Minus(At(id), At(points.front()))));
            if (const auto found = points_.find(id); found != points_.end()) {
                unknowns.push_back(found->second);
                unknowns.push_back(found->second + 1);
            }
        }
        for (const int id : curves) {
            if (Curve(id).kind == SketchCurveKind::Circle) {
                size = std::max(size, Radius(Curve(id)));
            }
        }
        const double step = kStep * std::max(size, 1.0e-3);
        Row row;
        double steepest = 0.0;
        for (const std::size_t unknown : unknowns) {
            const double before = values_[unknown];
            values_[unknown] = before + step;
            const double after = error();
            values_[unknown] = before - step;
            const double slope = (after - error()) / (2.0 * step);
            values_[unknown] = before;
            row.emplace_back(unknown, slope);
            steepest = std::max(steepest, std::abs(slope));
        }
        if (steepest < 1.0e-9) {
            return; // Holds nothing here
        }
        for (auto& entry : row) {
            entry.second /= steepest;
        }
        rows_.push_back(std::move(row));
    }

    void Meet(int a, int b) {
        Hold({a, b}, {}, [this, a, b]() { return At(a).u - At(b).u; });
        Hold({a, b}, {}, [this, a, b]() { return At(a).v - At(b).v; });
    }

    /// The end that both curves share, or 0.
    static int SharedEnd(const SketchCurve& a, const SketchCurve& b) {
        if (a.kind == SketchCurveKind::Circle || b.kind == SketchCurveKind::Circle) {
            return 0;
        }
        const auto ends = [](const SketchCurve& c) { return std::vector<int>(c.points.begin() + (c.kind == SketchCurveKind::Arc ? 1 : 0), c.points.end()); };
        for (const int end : ends(a)) {
            const auto others = ends(b);
            if (std::find(others.begin(), others.end(), end) != others.end()) {
                return end;
            }
        }
        return 0;
    }

    void Touch(const SketchCurve& a, const SketchCurve& b) {
        if (b.kind == SketchCurveKind::Line) {
            Touch(b, a);
            return;
        }
        const int center = b.points[0];
        const int shared = SharedEnd(a, b);
        const std::vector<int> both{a.id, b.id};
        if (a.kind == SketchCurveKind::Line) {
            if (shared != 0) {
                Hold({}, both, [this, &a, center, shared]() { return Dot(Unit(a), Minus(At(center), At(shared))); });
            } else {
                const double side = Off(At(center), a) < 0.0 ? -1.0 : 1.0;
                Hold({}, both, [this, &a, &b, center, side]() { return side * Off(At(center), a) - Radius(b); });
            }
            return;
        }
        const int other = a.points[0];
        if (shared != 0) {
            Hold({}, both, [this, other, center, shared]() {
                const Vec2 to = Minus(At(other), At(shared));
                return Cross(to, Minus(At(center), At(shared))) / std::max(Length(to), 1.0e-12);
            });
            return;
        }
        const double gap = Length(Minus(At(other), At(center)));
        const bool isInside = std::abs(gap - std::abs(Radius(a) - Radius(b))) < std::abs(gap - Radius(a) - Radius(b));
        const double sign = Radius(a) < Radius(b) ? -1.0 : 1.0;
        Hold({}, both, [this, &a, &b, other, center, isInside, sign]() {
            return Length(Minus(At(other), At(center))) - (isInside ? sign * (Radius(a) - Radius(b)) : Radius(a) + Radius(b));
        });
    }

    void Add(const SketchConstraint& c) {
        const auto curve = [&](std::size_t i) -> const SketchCurve& { return Curve(c.curves[i]); };
        const std::vector<int> ends = c.points.size() < 2 && !c.curves.empty() && c.kind != SketchConstraintKind::Fixed ? curve(0).points : c.points;
        switch (c.kind) {
        case SketchConstraintKind::Coincident: Meet(c.points[0], c.points[1]); break;
        case SketchConstraintKind::Concentric: Meet(curve(0).points[0], curve(1).points[0]); break;
        case SketchConstraintKind::PointOnCurve:
            if (curve(0).kind == SketchCurveKind::Line) {
                Hold(c.points, c.curves, [&]() { return Off(At(c.points[0]), curve(0)); });
            } else {
                Hold(c.points, c.curves, [&]() { return Length(Minus(At(c.points[0]), At(curve(0).points[0]))) - Radius(curve(0)); });
            }
            break;
        case SketchConstraintKind::Horizontal:
        case SketchConstraintKind::VerticalDistance: Hold(ends, {}, [&]() { return At(ends[0]).v - At(ends[1]).v; }); break;
        case SketchConstraintKind::Vertical:
        case SketchConstraintKind::HorizontalDistance: Hold(ends, {}, [&]() { return At(ends[0]).u - At(ends[1]).u; }); break;
        case SketchConstraintKind::Parallel: Hold({}, c.curves, [&]() { return Cross(Unit(curve(0)), Unit(curve(1))); }); break;
        case SketchConstraintKind::Perpendicular: Hold({}, c.curves, [&]() { return Dot(Unit(curve(0)), Unit(curve(1))); }); break;
        case SketchConstraintKind::Angle:
            Hold({}, c.curves, [&]() { return std::atan2(Cross(Unit(curve(0)), Unit(curve(1))), Dot(Unit(curve(0)), Unit(curve(1)))); });
            break;
        case SketchConstraintKind::Tangent: Touch(curve(0), curve(1)); break;
        case SketchConstraintKind::Equal:
            if (curve(0).kind == SketchCurveKind::Line) {
                Hold({}, c.curves, [&]() { return Length(Along(curve(0))) - Length(Along(curve(1))); });
            } else {
                Hold({}, c.curves, [&]() { return Radius(curve(0)) - Radius(curve(1)); });
            }
            break;
        case SketchConstraintKind::Symmetric:
            Hold(c.points, c.curves, [&]() { return Off(At(c.points[0]), curve(0)) + Off(At(c.points[1]), curve(0)); });
            Hold(c.points, c.curves, [&]() { return Dot(Unit(curve(0)), Minus(At(c.points[0]), At(c.points[1]))); });
            break;
        case SketchConstraintKind::Distance: Hold(c.points, {}, [&]() { return Length(Minus(At(c.points[0]), At(c.points[1]))); }); break;
        case SketchConstraintKind::PointLineDistance:
        case SketchConstraintKind::LineDiameter: Hold(c.points, c.curves, [&]() { return Off(At(c.points[0]), curve(0)); }); break;
        case SketchConstraintKind::Radius:
        case SketchConstraintKind::Diameter: Hold({}, c.curves, [&]() { return Radius(curve(0)); }); break;
        case SketchConstraintKind::Midpoint: {
            const int from = curve(0).points[0];
            const int to = curve(0).points[1];
            Hold(c.points, c.curves, [&]() { return 2.0 * At(c.points[0]).u - At(from).u - At(to).u; });
            Hold(c.points, c.curves, [&]() { return 2.0 * At(c.points[0]).v - At(from).v - At(to).v; });
            break;
        }
        case SketchConstraintKind::Fixed:
            if (c.curves.empty()) {
                Hold(c.points, {}, [&]() { return At(c.points[0]).u; });
                Hold(c.points, {}, [&]() { return At(c.points[0]).v; });
            } else {
                Hold({}, c.curves, [&]() { return Radius(curve(0)); });
            }
            break;
        }
    }

    [[nodiscard]] std::vector<bool> FreeUnknowns(SketchFreedom& out) const {
        // Unknowns that no constraint ties together are looked at on their own.
        std::vector<std::size_t> parent(values_.size());
        std::iota(parent.begin(), parent.end(), std::size_t{0});
        const auto root = [&](std::size_t i) {
            while (parent[i] != i) {
                i = parent[i] = parent[parent[i]];
            }
            return i;
        };
        for (const auto& row : rows_) {
            for (const auto& entry : row) {
                parent[root(entry.first)] = root(row.front().first);
            }
        }
        std::map<std::size_t, std::vector<std::size_t>> groups;
        for (std::size_t i = 0; i < values_.size(); ++i) {
            groups[root(i)].push_back(i);
        }
        std::map<std::size_t, std::vector<const Row*>> held;
        for (const auto& row : rows_) {
            held[root(row.front().first)].push_back(&row);
        }
        std::vector<bool> isFree(values_.size(), true);
        for (const auto& [first, unknowns] : groups) {
            const auto rows = held.find(first);
            if (unknowns.size() > kTooMany) {
                out.isKnown = false;
            } else if (rows != held.end()) {
                out.ways -= static_cast<int>(Eliminate(unknowns, rows->second, isFree));
            }
            out.ways += static_cast<int>(unknowns.size());
        }
        return isFree;
    }

    /// An unknown is held when the constraints can be combined to one that names nothing else. Returns how many
    /// ways to move the constraints take away together.
    static std::size_t Eliminate(const std::vector<std::size_t>& unknowns, const std::vector<const Row*>& rows, std::vector<bool>& isFree) {
        std::map<std::size_t, std::size_t> column;
        for (std::size_t i = 0; i < unknowns.size(); ++i) {
            column[unknowns[i]] = i;
        }
        std::vector<std::vector<double>> m;
        for (const Row* row : rows) {
            auto& line = m.emplace_back(unknowns.size(), 0.0);
            for (const auto& [unknown, slope] : *row) {
                line[column[unknown]] += slope;
            }
        }
        std::vector<std::size_t> pivots; // The column of each row that is done
        std::vector<bool> isPivot(unknowns.size(), false);
        for (std::size_t done = 0; done < m.size(); ++done) {
            std::size_t bestRow = done;
            std::size_t bestColumn = 0;
            double best = 0.0;
            for (std::size_t r = done; r < m.size(); ++r) {
                for (std::size_t k = 0; k < unknowns.size(); ++k) {
                    if (std::abs(m[r][k]) > best) {
                        best = std::abs(m[r][k]);
                        bestRow = r;
                        bestColumn = k;
                    }
                }
            }
            if (best < kNothing) {
                break;
            }
            std::swap(m[done], m[bestRow]);
            for (auto& value : m[done]) {
                value /= best;
            }
            const double sign = m[done][bestColumn];
            for (auto& value : m[done]) {
                value *= sign;
            }
            for (std::size_t r = 0; r < m.size(); ++r) {
                const double factor = m[r][bestColumn];
                if (r == done || factor == 0.0) {
                    continue;
                }
                for (std::size_t k = 0; k < unknowns.size(); ++k) {
                    m[r][k] -= factor * m[done][k];
                }
            }
            isPivot[bestColumn] = true;
            pivots.push_back(bestColumn);
        }
        for (std::size_t r = 0; r < pivots.size(); ++r) {
            bool isHeld = true;
            for (std::size_t k = 0; k < unknowns.size() && isHeld; ++k) {
                isHeld = isPivot[k] || std::abs(m[r][k]) < kNothing;
            }
            isFree[unknowns[pivots[r]]] = !isHeld;
        }
        return pivots.size();
    }

    const SketchData& sketch_;
    std::map<int, Vec2> places_;
    std::map<int, std::size_t> points_; // Where the first coordinate is in values_
    std::map<int, std::size_t> radii_;
    std::vector<double> values_;
    std::vector<Row> rows_;
};

} // namespace

SketchFreedom FreedomOf(const SketchData& sketch) {
    return Slopes(sketch).Result();
}

} // namespace spark3d::sketch
