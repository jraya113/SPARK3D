#include "round_solid_parts.hpp"

#include <GeomAPI_Interpolate.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Geom_Line.hxx>
#include <NCollection_HArray1.hxx>
#include <Precision.hxx>
#include <math_Jacobi.hxx>
#include <math_Matrix.hxx>
#include <math_Vector.hxx>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>
#include <vector>

// The corners and edges where the regions meet.
namespace spark3d::kernel::round_solid {

Index RoundBuilder::Following(Index half) const {
    Index next = ClosedMesh::Next(half);
    while (!OnOutline(next)) {
        next = ClosedMesh::Next(mesh_.twins[next]);
    }
    return next;
}

double RoundBuilder::DistanceTo(Index region, const gp_Pnt& p) const {
    if (IsRound(region)) {
        return std::abs(SurfaceOf(region).Distance(p));
    }
    return std::abs(gp_Vec(regions_.flats[region].origin, p).Dot(regions_.flats[region].normal));
}

gp_Pnt RoundBuilder::NearestOn(Index region, const gp_Pnt& p) const {
    if (IsRound(region)) {
        return SurfaceOf(region).Nearest(p).first;
    }
    const FlatRegion& flat = regions_.flats[region];
    return p.Translated(flat.normal * -gp_Vec(flat.origin, p).Dot(flat.normal));
}

gp_Pnt RoundBuilder::OnBoth(const SharedRun& run, const gp_Pnt& start, double reach) const {
    gp_Pnt p = start;
    for (int i = 0; i < 200; ++i) {
        const gp_Pnt next = NearestOn(run.regions[1], NearestOn(run.regions[0], p));
        const double moved = next.Distance(p);
        p = next;
        if (moved < 1.0e-10) {
            break;
        }
    }
    const bool found = DistanceTo(run.regions[0], p) <= tolerance_ && DistanceTo(run.regions[1], p) <= tolerance_;
    return found && p.Distance(start) <= reach ? p : start;
}

void RoundBuilder::PlaceCorners() {
    std::vector<std::vector<Index>> around(points_.size());
    for (Index half = 0; half < mesh_.twins.size(); ++half) {
        auto& list = around[mesh_.From(half)];
        if (const Index region = regions_.regionOf[half / 3]; std::find(list.begin(), list.end(), region) == list.end()) {
            list.push_back(region);
        }
    }
    for (std::size_t p = 0; p < points_.size(); ++p) {
        if (accuracy_.straightFacets && std::any_of(around[p].begin(), around[p].end(), [this](Index r) { return !IsRound(r) || regions_.rounds[r - flatCount_].plain; })) {
            continue;
        }
        if (around[p].size() > 2 && std::any_of(around[p].begin(), around[p].end(), [this](Index r) { return IsRound(r); })) {
            points_[p] = MeetingPoint(around[p], points_[p]);
        }
    }
}

double RoundBuilder::FarthestFrom(const std::vector<Index>& regions, const gp_Pnt& p) const {
    double most = 0.0;
    for (const Index r : regions) {
        most = std::max(most, DistanceTo(r, p));
    }
    return most;
}

gp_Pnt RoundBuilder::MeetingPoint(const std::vector<Index>& regions, const gp_Pnt& start) const {
    gp_Pnt best = start;
    double least = FarthestFrom(regions, start);
    // Surfaces that nearly touch say little about the place along them. The higher limits leave that out.
    for (const double limit : {1.0e-7, 1.0e-4, 1.0e-2}) {
        gp_Pnt p = start;
        for (int round = 0; round < 20; ++round) {
            math_Matrix sum(1, 3, 1, 3, 0.0);
            gp_XYZ pull;
            for (const Index r : regions) {
                const gp_Vec normal = IsRound(r) ? SurfaceOf(r).Nearest(p).second : regions_.flats[r].normal;
                const double off = IsRound(r) ? SurfaceOf(r).Distance(p) : gp_Vec(regions_.flats[r].origin, p).Dot(normal);
                for (int i = 1; i <= 3; ++i) {
                    for (int k = 1; k <= 3; ++k) {
                        sum(i, k) += normal.Coord(i) * normal.Coord(k);
                    }
                }
                pull -= normal.XYZ() * off;
            }
            const math_Jacobi solver(sum);
            if (!solver.IsDone()) {
                break;
            }
            gp_XYZ step;
            for (int i = 1; i <= 3; ++i) {
                if (solver.Value(i) > limit) {
                    math_Vector way(1, 3);
                    solver.Vector(i, way);
                    const gp_XYZ along(way(1), way(2), way(3));
                    step += along * (along.Dot(pull) / solver.Value(i));
                }
            }
            p.ChangeCoord() += step;
            if (step.Modulus() < 1.0e-12) {
                break;
            }
        }
        if (p.Distance(start) > 3.0 * tolerance_) {
            continue;
        }
        if (const double off = FarthestFrom(regions, p); off < 0.5 * least) {
            least = off;
            best = p;
        }
    }
    return best;
}

void RoundBuilder::FindRuns() {
    const auto count = static_cast<Index>(mesh_.twins.size());
    std::vector<int> degree(mesh_.points.size(), 0);
    for (Index half = 0; half < count; ++half) {
        degree[mesh_.From(half)] += OnOutline(half) ? 1 : 0;
    }
    runOf_.assign(count, {0, true});
    std::vector<char> used(count, 0);
    const auto store = [&](SharedRun run) {
        for (const Index half : run.halves) {
            used[half] = used[mesh_.twins[half]] = 1;
            runOf_[half] = {runs_.size(), true};
            runOf_[mesh_.twins[half]] = {runs_.size(), false};
        }
        runs_.push_back(std::move(run));
    };
    const auto follow = [&](Index first) {
        SharedRun run;
        run.regions = {regions_.regionOf[first / 3], regions_.regionOf[mesh_.twins[first] / 3]};
        Index half = first;
        do {
            run.halves.push_back(half);
            if (degree[mesh_.To(half)] != 2) {
                half = kNone;
                break;
            }
            half = Following(half);
        } while (half != first);
        run.closed = half != kNone;
        run.plain = IsPlain(run.regions);
        if ((!run.plain && (IsRound(run.regions[0]) || IsRound(run.regions[1]))) || (!run.closed && IsStraight(run))) {
            store(std::move(run));
            return;
        }
        for (const Index single : run.halves) { // Two planes that hardly differ can meet along a bent line.
            SharedRun part;
            part.regions = run.regions;
            part.plain = run.plain;
            part.halves = {single};
            store(std::move(part));
        }
    };
    for (const bool onlyFixed : {true, false}) {
        for (Index half = 0; half < count; ++half) {
            if (used[half] == 0 && OnOutline(half) && (!onlyFixed || degree[mesh_.From(half)] != 2)) {
                follow(half);
            }
        }
    }
}

std::vector<gp_Pnt> RoundBuilder::PointsOf(const SharedRun& run) const {
    std::vector<gp_Pnt> points{points_[mesh_.From(run.halves.front())]};
    for (const Index half : run.halves) {
        points.push_back(points_[mesh_.To(half)]);
    }
    return points;
}

bool RoundBuilder::IsStraight(const SharedRun& run) const {
    const auto points = PointsOf(run);
    const gp_Vec whole(points.front(), points.back());
    const double length = whole.Magnitude();
    if (!(length > mesh_.tolerance)) {
        return false;
    }
    double before = 0.0;
    for (const auto& p : points) {
        const gp_Vec part(points.front(), p);
        const double along = part.Dot(whole) / length;
        if (part.Crossed(whole).Magnitude() > mesh_.Flatness() * length || along < before) {
            return false;
        }
        before = along;
    }
    return true;
}

double RoundBuilder::DeviationOf(const SharedRun& run, const Handle(Geom_Curve) & curve, double first, double last) const {
    const std::size_t count = 8 * run.halves.size() + 8;
    double most = 0.0;
    for (std::size_t i = 0; i <= count; ++i) {
        const gp_Pnt p = curve->Value(first + (last - first) * static_cast<double>(i) / static_cast<double>(count));
        most = std::max({most, DistanceTo(run.regions[0], p), DistanceTo(run.regions[1], p)});
    }
    return most;
}

bool RoundBuilder::MakeCurve(SharedRun& run) const {
    const auto points = PointsOf(run);
    const auto keep = [&](const Handle(Geom_Curve) & curve, double first, double last, double limit) {
        const double deviation = DeviationOf(run, curve, first, last);
        if (!(deviation <= limit)) {
            return false;
        }
        run.curve = curve;
        run.first = first;
        run.last = last;
        run.deviation = deviation;
        return true;
    };
    const bool flat = !IsRound(run.regions[0]) && !IsRound(run.regions[1]);
    if (const gp_Vec along(points.front(), points.back()); !run.closed && (flat ? along.Magnitude() > mesh_.tolerance : IsStraight(run))) {
        const Handle(Geom_Line) line = new Geom_Line(points.front(), gp_Dir(along));
        constexpr double kMostBeside = 8.0; // Times the tolerance
        if (keep(line, 0.0, along.Magnitude(), flat ? 1.0e100 : run.plain ? kMostBeside * tolerance_
                                                                          : tolerance_)) {
            return true;
        }
    }
    if (flat || run.plain) {
        return false;
    }

    // The corners of the mesh, and places between them where both surfaces meet
    std::vector<gp_Pnt> exact;
    constexpr int kBetween = 4;
    for (std::size_t i = 0; i + 1 < points.size(); ++i) {
        const double reach = points[i].Distance(points[i + 1]);
        for (int k = 0; k < kBetween; ++k) {
            const gp_Vec part = gp_Vec(points[i], points[i + 1]) * (static_cast<double>(k) / kBetween);
            const gp_Pnt p = OnBoth(run, points[i].Translated(part), k == 0 ? 3.0 * tolerance_ : reach);
            if (exact.empty() || p.Distance(exact.back()) > 1.0e-3 * reach / kBetween) {
                exact.push_back(p);
            }
        }
    }
    if (!run.closed) {
        exact.push_back(OnBoth(run, points.back(), 3.0 * tolerance_));
    }

    // Where two surfaces only touch, as at the end of a rounded edge, places between the corners are
    // not exact. So the corners come first.
    std::vector<gp_Pnt> corners(points.begin(), points.end() - (run.closed ? 1 : 0));
    for (auto& p : corners) {
        p = OnBoth(run, p, 3.0 * tolerance_);
    }
    const bool isWhole = run.closed || mesh_.From(run.halves.front()) == mesh_.To(run.halves.back());
    for (const auto* list : {&corners, &exact}) {
        const auto circle = CircleThrough(*list, run.closed);
        if (circle && keep(circle->first, 0.0, isWhole ? kTurn : circle->second, tolerance_)) {
            return true;
        }
    }

    const std::size_t n = exact.size();
    const Handle(NCollection_HArray1<gp_Pnt>) through = new NCollection_HArray1<gp_Pnt>(1, static_cast<int>(n));
    for (std::size_t i = 0; i < n; ++i) {
        through->SetValue(static_cast<int>(i) + 1, exact[i]);
    }
    GeomAPI_Interpolate spline(through, run.closed, Precision::Confusion());
    spline.Perform();
    if (!spline.IsDone()) {
        return false;
    }
    const Handle(Geom_BSplineCurve) curve = spline.Curve();
    if (keep(curve, curve->FirstParameter(), curve->LastParameter(), 4.0 * tolerance_)) {
        return true;
    }
    // A facet of a surface that was not found leans too little against its round neighbour for a
    // clean line between them. Its own side has to do, with the distance as its accuracy.
    if (run.halves.size() != 1) {
        return false;
    }
    const gp_Vec side(points.front(), points.back());
    return keep(new Geom_Line(points.front(), gp_Dir(side)), 0.0, side.Magnitude(), 0.1 * side.Magnitude());
}

} // namespace spark3d::kernel::round_solid
