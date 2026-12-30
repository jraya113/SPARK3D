#include "spark3d/sketch/profile_check.hpp"

#include "sketch_geometry.hpp"
#include "sketch_solve.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>

namespace spark3d::sketch {

namespace {

using document::SketchConstraint;
using document::SketchConstraintKind;
using document::SketchCurve;
using document::SketchData;

constexpr double kMeets = 1.0e-4; // As for the open ends that the sketch marks

struct Box {
    Vec2 low{1.0e300, 1.0e300};
    Vec2 high{-1.0e300, -1.0e300};

    void Add(const Vec2& p) {
        low = {std::min(low.u, p.u), std::min(low.v, p.v)};
        high = {std::max(high.u, p.u), std::max(high.v, p.v)};
    }
    [[nodiscard]] bool Meets(const Box& other, double reach) const {
        return low.u <= other.high.u + reach && other.low.u <= high.u + reach && low.v <= other.high.v + reach &&
               other.low.v <= high.v + reach;
    }
};

/// A curve of the profile with what the checks need of it
struct Piece {
    const SketchCurve* curve = nullptr;
    ProfileCurve shape;
    std::vector<Vec2> samples;
    Box box;
};

struct End {
    int point = 0;
    std::size_t piece = 0;
    Vec2 at{};
};

bool HasEnds(const Piece& piece) {
    return piece.shape.kind != SketchCurveKind::Circle && piece.shape.kind != SketchCurveKind::Ellipse;
}

/// Lines, circles and arcs can hold a point by a constraint.
bool TakesPoint(const SketchCurve& c) {
    return c.kind == SketchCurveKind::Line || c.kind == SketchCurveKind::Circle || c.kind == SketchCurveKind::Arc;
}

std::vector<Piece> PiecesOf(const SketchData& sketch) {
    std::vector<Piece> out;
    for (const auto& curve : sketch.curves) {
        if (curve.construction || curve.centerline) {
            continue;
        }
        Piece piece{&curve, document::GeometryOf(sketch, curve), {}, {}};
        piece.samples = kernel::SampleCurve(piece.shape);
        for (const auto& p : piece.samples) {
            piece.box.Add(p);
        }
        out.push_back(std::move(piece));
    }
    return out;
}

/// Both ends of a curve. A closed spline has none.
std::vector<End> EndsOf(const std::vector<Piece>& pieces, std::size_t i) {
    if (!HasEnds(pieces[i])) {
        return {};
    }
    const auto& ids = pieces[i].curve->points;
    const auto& places = pieces[i].shape.points;
    const std::size_t first = pieces[i].shape.kind == SketchCurveKind::Arc ? 1 : 0;
    if (Distance(places[first], places.back()) < kMeets) {
        return {};
    }
    return {{ids[first], i, places[first]}, {ids.back(), i, places.back()}};
}

/// The ends that meet nothing
std::vector<End> LooseEnds(const std::vector<Piece>& pieces) {
    std::vector<End> loose;
    for (std::size_t i = 0; i < pieces.size(); ++i) {
        for (const End& end : EndsOf(pieces, i)) {
            Box around;
            around.Add(end.at);
            bool meets = false;
            for (std::size_t k = 0; k < pieces.size() && !meets; ++k) {
                meets = k != i && around.Meets(pieces[k].box, 2.0 * kMeets) && DistanceTo(pieces[k].shape, end.at) < kMeets;
            }
            if (!meets) {
                loose.push_back(end);
            }
        }
    }
    return loose;
}

/// The place of the curve that is nearest to `at`, for the kinds that a point can be put on
Vec2 NearestOn(const ProfileCurve& curve, const Vec2& at) {
    return PointAt(curve, std::clamp(ParameterAt(curve, at), 0.0, 1.0));
}

bool IsFixed(const SketchData& sketch, int point) {
    return document::FindPoint(sketch, point)->fixed;
}

/// What the loose end `i` belongs to: another loose end first, then the nearest curve.
ProfileIssue IssueAt(const SketchData& sketch, const std::vector<Piece>& pieces, const std::vector<End>& loose, std::size_t i, double largestGap) {
    const End& end = loose[i];
    ProfileIssue issue{ProfileIssueKind::OpenEnd, end.at, end.at, {pieces[end.piece].curve->id}, 0, 0};
    const auto nearTo = [&](std::size_t from) {
        std::vector<std::size_t> out;
        for (std::size_t k = 0; k < loose.size(); ++k) {
            if (loose[k].piece != loose[from].piece && Distance(loose[k].at, loose[from].at) <= largestGap) {
                out.push_back(k);
            }
        }
        return out;
    };
    if (const auto others = nearTo(i); !others.empty()) {
        const auto nearest = *std::min_element(others.begin(), others.end(), [&](std::size_t a, std::size_t b) {
            return Distance(loose[a].at, end.at) < Distance(loose[b].at, end.at);
        });
        issue.kind = ProfileIssueKind::Gap;
        issue.to = loose[nearest].at;
        issue.curves.push_back(pieces[loose[nearest].piece].curve->id);
        // With a third end near by, only the user knows which two belong together.
        if (others.size() == 1 && nearTo(nearest).size() == 1 && !(IsFixed(sketch, end.point) && IsFixed(sketch, loose[nearest].point))) {
            issue.end = end.point;
            issue.otherEnd = loose[nearest].point;
        }
        return issue;
    }
    double least = largestGap;
    for (std::size_t k = 0; k < pieces.size(); ++k) {
        const double gap = k == end.piece ? largestGap : DistanceTo(pieces[k].shape, end.at);
        if (gap >= least) {
            continue;
        }
        least = gap;
        issue.kind = ProfileIssueKind::Gap;
        issue.curves = {pieces[end.piece].curve->id, pieces[k].curve->id};
        issue.end = TakesPoint(*pieces[k].curve) && !(IsFixed(sketch, end.point) && pieces[k].curve->fixed) ? end.point : 0;
        issue.to = TakesPoint(*pieces[k].curve) ? NearestOn(pieces[k].shape, end.at) : end.at;
    }
    return issue;
}

/// Some place in the middle of what two lines, circles or arcs have in common when they lie on each other
std::optional<Vec2> OverlapOf(const Piece& a, const Piece& b) {
    if (!TakesPoint(*a.curve) || !TakesPoint(*b.curve) || (a.shape.kind == SketchCurveKind::Line) != (b.shape.kind == SketchCurveKind::Line)) {
        return std::nullopt;
    }
    if (a.shape.kind != SketchCurveKind::Line) {
        const auto radius = [](const ProfileCurve& c) { return c.kind == SketchCurveKind::Circle ? c.radius : Distance(c.points[0], c.points[1]); };
        if (Distance(a.shape.points[0], b.shape.points[0]) > kMeets || std::abs(radius(a.shape) - radius(b.shape)) > kMeets) {
            return std::nullopt;
        }
    }
    // Curves that only touch share one place. Those that lie on each other share several.
    const auto shared = [](const Piece& of, const Piece& with) {
        constexpr int kParts = 24;
        std::vector<Vec2> out;
        for (int i = 0; i <= kParts; ++i) {
            const Vec2 at = PointAt(of.shape, static_cast<double>(i) / kParts);
            if (DistanceTo(with.shape, at) < kMeets) {
                out.push_back(at);
            }
        }
        return out;
    };
    for (const auto& [of, with] : {std::pair(&a, &b), std::pair(&b, &a)}) { // The shorter one tells it.
        const auto places = shared(*of, *with);
        if (places.size() > 1 && Distance(places.front(), places[places.size() / 2]) > 10.0 * kMeets) {
            return places[places.size() / 2];
        }
    }
    return std::nullopt;
}

bool IsAnEnd(const Piece& piece, const Vec2& at) {
    if (!HasEnds(piece)) {
        return false;
    }
    const std::size_t first = piece.shape.kind == SketchCurveKind::Arc ? 1 : 0;
    return Distance(piece.shape.points[first], at) < kMeets || Distance(piece.shape.points.back(), at) < kMeets;
}

void FindOverlapsAndCrossings(const std::vector<Piece>& pieces, std::vector<ProfileIssue>& overlaps, std::vector<ProfileIssue>& crossings) {
    for (std::size_t i = 0; i < pieces.size(); ++i) {
        for (std::size_t k = i + 1; k < pieces.size(); ++k) {
            const Piece& a = pieces[i];
            const Piece& b = pieces[k];
            if (!a.box.Meets(b.box, kMeets)) {
                continue;
            }
            const std::vector<int> both{a.curve->id, b.curve->id};
            if (const auto at = OverlapOf(a, b)) {
                overlaps.push_back({ProfileIssueKind::Overlap, *at, *at, both, 0, 0});
                continue;
            }
            for (const Vec2& at : kernel::IntersectCurves(a.shape, b.shape)) {
                if (!IsAnEnd(a, at) && !IsAnEnd(b, at)) { // Not where one ends on the other
                    crossings.push_back({ProfileIssueKind::Crossing, at, at, both, 0, 0});
                }
            }
        }
    }
}

/// Where a spline crosses itself
std::optional<Vec2> SelfCrossingOf(const Piece& piece) {
    if (piece.shape.kind != SketchCurveKind::Spline && piece.shape.kind != SketchCurveKind::ControlSpline) {
        return std::nullopt;
    }
    const auto& p = piece.samples;
    const auto side = [](const Vec2& a, const Vec2& b, const Vec2& c) { return (b.u - a.u) * (c.v - a.v) - (b.v - a.v) * (c.u - a.u); };
    for (std::size_t i = 0; i + 1 < p.size(); ++i) {
        for (std::size_t k = i + 2; k + 1 < p.size(); ++k) {
            const double a = side(p[k], p[k + 1], p[i]);
            const double b = side(p[k], p[k + 1], p[i + 1]);
            const double c = side(p[i], p[i + 1], p[k]);
            const double d = side(p[i], p[i + 1], p[k + 1]);
            if (a * b < 0.0 && c * d < 0.0) {
                const double t = a / (a - b);
                return Vec2{p[i].u + t * (p[i + 1].u - p[i].u), p[i].v + t * (p[i + 1].v - p[i].v)};
            }
        }
    }
    return std::nullopt;
}

/// The most that a point has moved between two versions with the same points
double MostMoved(const SketchData& before, const SketchData& after) {
    double most = 0.0;
    for (std::size_t i = 0; i < before.points.size(); ++i) {
        most = std::max(most, Distance(before.points[i].at, after.points[i].at));
    }
    return most;
}

} // namespace

std::vector<ProfileIssue> CheckProfile(const SketchData& sketch, double largestGap) {
    const auto pieces = PiecesOf(sketch);
    const auto loose = LooseEnds(pieces);
    std::vector<ProfileIssue> out;
    std::vector<ProfileIssue> open;
    for (std::size_t i = 0; i < loose.size(); ++i) {
        auto issue = IssueAt(sketch, pieces, loose, i, std::max(largestGap, 0.0));
        if (issue.kind == ProfileIssueKind::OpenEnd) {
            open.push_back(std::move(issue));
            continue;
        }
        const bool isListed = std::any_of(out.begin(), out.end(), [&](const auto& each) { // From the other side
            return Distance(each.at, issue.to) < kMeets && Distance(each.to, issue.at) < kMeets;
        });
        if (!isListed) {
            out.push_back(std::move(issue));
        }
    }
    out.insert(out.end(), open.begin(), open.end());
    std::vector<ProfileIssue> crossings;
    FindOverlapsAndCrossings(pieces, out, crossings);
    for (const auto& piece : pieces) {
        if (const auto at = SelfCrossingOf(piece)) {
            out.push_back({ProfileIssueKind::SelfCrossing, *at, *at, {piece.curve->id}, 0, 0});
        }
    }
    out.insert(out.end(), crossings.begin(), crossings.end());
    return out;
}

ClosedGaps CloseGaps(const SketchData& sketch, double largestGap) {
    ClosedGaps out{sketch, 0, 0, 0.0};
    for (const auto& issue : CheckProfile(sketch, largestGap)) {
        if (!issue.CanClose()) {
            continue;
        }
        SketchData trial = out.sketch;
        trial.constraints.push_back(issue.otherEnd != 0
                                        ? SketchConstraint{trial.nextId, SketchConstraintKind::Coincident, {issue.end, issue.otherEnd}, {}, 0.0, false}
                                        : SketchConstraint{trial.nextId, SketchConstraintKind::PointOnCurve, {issue.end}, {issue.curves[1]}, 0.0, false});
        ++trial.nextId;
        const bool fits = SolveSketch(trial).Ok();
        const double moved = fits ? MostMoved(sketch, trial) : 0.0;
        if (!fits || moved > largestGap + kMeets) {
            ++out.left;
            continue;
        }
        out.sketch = std::move(trial);
        out.moved = std::max(out.moved, moved);
        ++out.closed;
    }
    return out;
}

} // namespace spark3d::sketch
