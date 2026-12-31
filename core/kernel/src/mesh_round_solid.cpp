// Builds solids whose round parts are exact faces, from a mesh and the surfaces found in it.
#include "mesh_round.hpp"

#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <BRepLib.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <GProp_GProps.hxx>
#include <Geom2dAPI_Interpolate.hxx>
#include <Geom2d_BSplineCurve.hxx>
#include <Geom2d_Line.hxx>
#include <GeomAPI_Interpolate.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Geom_Circle.hxx>
#include <Geom_Line.hxx>
#include <Geom_Plane.hxx>
#include <Geom_TrimmedCurve.hxx>
#include <NCollection_HArray1.hxx>
#include <Precision.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Solid.hxx>
#include <TopoDS_Vertex.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Circ.hxx>
#include <gp_Dir2d.hxx>
#include <gp_Pnt2d.hxx>
#include <gp_Vec2d.hxx>
#include <math_Jacobi.hxx>
#include <math_Matrix.hxx>
#include <math_Vector.hxx>

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>
#include <string>

namespace spark3d::kernel {

namespace {

using Kind = RoundSurface::Kind;
constexpr double kTurn = 2.0 * std::numbers::pi;

/// The value that is a whole number of turns away and closest to `near`
double Unwrapped(double value, double near) {
    return value + kTurn * std::round((near - value) / kTurn);
}

/// A piece of an outline between two corners of the solid.
struct Piece {
    TopoDS_Edge edge;
    double first = 0.0;
    double last = 0.0;
    TopoDS_Vertex from;
    TopoDS_Vertex to;
};

/// The outline that two regions share, from one place where a third region begins to the next.
struct SharedRun {
    std::array<Index, 2> regions{kNone, kNone}; // On the left, and on the right
    std::vector<Index> halves;                  // As they run around the region on the left
    bool closed = false;                        // Comes back to its start without meeting a third region
    Handle(Geom_Curve) curve;
    double first = 0.0;
    double last = 0.0;
    double deviation = 0.0;
    bool plain = false;         // Straight from one corner of the mesh to the next
    std::vector<double> breaks; // Where it needs a corner for the seam of a round face
    std::vector<Piece> pieces;
};

struct Step {
    std::size_t run = 0;
    bool forward = true;
};
using Loop = std::vector<Step>;

struct OrientedPiece {
    const Piece* piece = nullptr;
    bool forward = true;

    [[nodiscard]] const TopoDS_Vertex& Start() const { return forward ? piece->from : piece->to; }
};

/// How a round face is cut open so that it can be laid out flat.
struct Layout {
    RoundSurface surface;
    std::vector<Loop> loops; // As they run around the outside of the surface
    bool full = false;       // The whole surface of a ball or a ring
    bool hasSeam = false;
    int around = 0; // 0 when the seam follows v at one place of u, else 1
    double seam = 0.0;
    /// The two ends of the seam: a loop around, or a pole
    struct End {
        std::optional<std::size_t> loop;
        double pole = 0.0;
        std::size_t run = 0; // Where the seam meets the loop: a break of this run, or else a corner
        std::optional<double> at;
        Index corner = kNone;
    };
    std::array<End, 2> ends;
};

class RoundBuilder {
public:
    RoundBuilder(const ClosedMesh& mesh, const MixedRegions& regions, const std::vector<int>& owners, const RoundAccuracy& accuracy)
        : mesh_(mesh), regions_(regions), owners_(owners), accuracy_(accuracy), tolerance_(accuracy.tolerance), points_(mesh.points),
          flatCount_(regions.flats.size()), bad_(regions.flats.size() + regions.rounds.size(), 0), vertices_(mesh.points.size()) {}

    RoundSolid Run() {
        FindRuns();
        PlaceCorners();
        for (auto& run : runs_) {
            bool made = false;
            try {
                made = MakeCurve(run);
            } catch (const Standard_Failure&) { // Places too close to each other for a curve
            }
            if (!made) {
                MarkBad(run);
            }
        }
        if (IsAnyBad()) {
            return {TopoDS_Shape(), bad_, {}};
        }
        FindLoops();
        std::vector<std::optional<Layout>> layouts(regions_.rounds.size());
        for (std::size_t i = 0; i < regions_.rounds.size(); ++i) {
            layouts[i] = Plan(i);
            if (!layouts[i]) {
                bad_[flatCount_ + i] = 1;
            }
        }
        if (IsAnyBad()) {
            return {TopoDS_Shape(), bad_, {}};
        }
        for (auto& run : runs_) {
            Cut(run);
        }
        std::vector<TopoDS_Face> faces;
        for (std::size_t i = 0; i < flatCount_; ++i) {
            faces.push_back(FlatFace(i));
        }
        for (std::size_t i = 0; i < regions_.rounds.size(); ++i) {
            try {
                faces.push_back(RoundFace(i, *layouts[i]));
            } catch (const Standard_Failure&) { // An outline too small to lay out. Its facets still work.
                bad_[flatCount_ + i] = 1;
            }
        }
        if (IsAnyBad()) {
            return {TopoDS_Shape(), bad_, {}};
        }
        const TopoDS_Shape solid = Assemble(faces);
        BRepLib::UpdateTolerances(solid);
        CheckAreas(faces);
        const BRepCheck_Analyzer check(solid, true);
        for (std::size_t i = 0; i < faces.size(); ++i) {
            if (!check.IsValid(faces[i])) {
                bad_[i] = 1;
            }
        }
        if (IsAnyBad() || !check.IsValid()) {
            return {TopoDS_Shape(), bad_, {}};
        }
        BRepLib::EncodeRegularity(solid);
        return {solid, {}, std::move(faces)};
    }

private:
    [[nodiscard]] bool IsRound(Index region) const { return region >= flatCount_; }
    [[nodiscard]] const RoundSurface& SurfaceOf(Index region) const { return regions_.rounds[region - flatCount_].surface; }
    /// Whether the outline between two regions follows the sides of the triangles. Beside a facet it always
    /// does, because a facet can be too narrow for a curve.
    [[nodiscard]] bool IsPlain(const std::array<Index, 2>& regions) const {
        const bool sides = accuracy_.straightFacets && IsRound(regions[0]) != IsRound(regions[1]);
        return sides || std::any_of(regions.begin(), regions.end(), [this](Index r) { return IsRound(r) && regions_.rounds[r - flatCount_].plain; });
    }
    [[nodiscard]] bool IsAnyBad() const {
        return std::any_of(bad_.begin(), bad_.end(), [](char b) { return b != 0; });
    }

    void MarkBad(const SharedRun& run) {
        // Between two flat faces, both are bad: without a line between them, neither has an outline.
        const bool flat = !IsRound(run.regions[0]) && !IsRound(run.regions[1]);
        for (const Index r : run.regions) {
            bad_[r] = flat || IsRound(r) || bad_[r] != 0 ? 1 : 0;
        }
    }

    [[nodiscard]] bool OnOutline(Index half) const {
        return regions_.regionOf[half / 3] != regions_.regionOf[mesh_.twins[half] / 3];
    }

    /// The half-edge that follows on the outline of the same region
    [[nodiscard]] Index Following(Index half) const {
        Index next = ClosedMesh::Next(half);
        while (!OnOutline(next)) {
            next = ClosedMesh::Next(mesh_.twins[next]);
        }
        return next;
    }

    [[nodiscard]] double DistanceTo(Index region, const gp_Pnt& p) const {
        if (IsRound(region)) {
            return std::abs(SurfaceOf(region).Distance(p));
        }
        return std::abs(gp_Vec(regions_.flats[region].origin, p).Dot(regions_.flats[region].normal));
    }

    [[nodiscard]] gp_Pnt NearestOn(Index region, const gp_Pnt& p) const {
        if (IsRound(region)) {
            return SurfaceOf(region).Nearest(p).first;
        }
        const FlatRegion& flat = regions_.flats[region];
        return p.Translated(flat.normal * -gp_Vec(flat.origin, p).Dot(flat.normal));
    }

    /// Moves a point to where both surfaces meet. Leaves it where it is when that is not close by.
    [[nodiscard]] gp_Pnt OnBoth(const SharedRun& run, const gp_Pnt& start, double reach) const {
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

    /// The corners of a mesh are a little off the exact surfaces, so exact edges would cross just before
    /// they reach one. This moves them to where all their surfaces meet.
    void PlaceCorners() {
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

    [[nodiscard]] double FarthestFrom(const std::vector<Index>& regions, const gp_Pnt& p) const {
        double most = 0.0;
        for (const Index r : regions) {
            most = std::max(most, DistanceTo(r, p));
        }
        return most;
    }

    [[nodiscard]] gp_Pnt MeetingPoint(const std::vector<Index>& regions, const gp_Pnt& start) const {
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

    void FindRuns() {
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

    [[nodiscard]] std::vector<gp_Pnt> PointsOf(const SharedRun& run) const {
        std::vector<gp_Pnt> points{points_[mesh_.From(run.halves.front())]};
        for (const Index half : run.halves) {
            points.push_back(points_[mesh_.To(half)]);
        }
        return points;
    }

    [[nodiscard]] bool IsStraight(const SharedRun& run) const {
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

    /// How far the curve leaves the two surfaces
    [[nodiscard]] double DeviationOf(const SharedRun& run, const Handle(Geom_Curve)& curve, double first, double last) const {
        const std::size_t count = 8 * run.halves.size() + 8;
        double most = 0.0;
        for (std::size_t i = 0; i <= count; ++i) {
            const gp_Pnt p = curve->Value(first + (last - first) * static_cast<double>(i) / static_cast<double>(count));
            most = std::max({most, DistanceTo(run.regions[0], p), DistanceTo(run.regions[1], p)});
        }
        return most;
    }

    /// The circle on which all points lie, and the angle of the last one. The first one is at 0.
    [[nodiscard]] std::optional<std::pair<Handle(Geom_Curve), double>> CircleThrough(const std::vector<gp_Pnt>& points, bool closed) const {
        const std::size_t n = points.size();
        if (n < 3) {
            return std::nullopt;
        }
        const gp_Pnt a = points.front();
        const gp_Pnt b = points[closed ? n / 3 : (n - 1) / 2];
        const gp_Pnt c = points[closed ? 2 * n / 3 : n - 1];
        gp_Vec normal = gp_Vec(a, b).Crossed(gp_Vec(b, c));
        if (!(normal.Magnitude() > 1.0e-9 * a.Distance(b) * b.Distance(c))) {
            return std::nullopt;
        }
        normal.Normalize();
        const gp_Vec u(a, b);
        const gp_Vec v(a, c);
        const gp_Vec w = u.Crossed(v);
        const gp_Vec to = (w.Crossed(u) * v.SquareMagnitude() + v.Crossed(w) * u.SquareMagnitude()) / (2.0 * w.SquareMagnitude());
        const gp_Pnt middle = a.Translated(to);
        const double radius = to.Magnitude();
        const bool fits = std::all_of(points.begin(), points.end(), [&](const gp_Pnt& p) {
            const gp_Vec from(middle, p);
            return std::abs(from.Magnitude() - radius) <= tolerance_ && std::abs(from.Dot(normal)) <= tolerance_;
        });
        if (!fits) {
            return std::nullopt;
        }
        const gp_Ax2 place(middle, gp_Dir(normal), gp_Dir(gp_Vec(middle, a)));
        const gp_Vec end(middle, points.back());
        const double last = std::atan2(end.Dot(gp_Vec(place.YDirection())), end.Dot(gp_Vec(place.XDirection())));
        return std::pair<Handle(Geom_Curve), double>{new Geom_Circle(place, radius), last <= 0.0 ? last + kTurn : last};
    }

    bool MakeCurve(SharedRun& run) const {
        const auto points = PointsOf(run);
        const auto keep = [&](const Handle(Geom_Curve)& curve, double first, double last, double limit) {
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
            if (keep(line, 0.0, along.Magnitude(), flat ? 1.0e100 : run.plain ? kMostBeside * tolerance_ : tolerance_)) {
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

    void FindLoops() {
        loopsOf_.assign(bad_.size(), {});
        std::vector<char> used(mesh_.twins.size(), 0);
        for (Index first = 0; first < mesh_.twins.size(); ++first) {
            if (used[first] != 0 || !OnOutline(first)) {
                continue;
            }
            const auto firstHalf = [&](Index half) {
                const auto& [run, forward] = runOf_[half];
                return forward ? runs_[run].halves.front() : mesh_.twins[runs_[run].halves.back()];
            };
            const auto lastHalf = [&](Index half) {
                const auto& [run, forward] = runOf_[half];
                return forward ? runs_[run].halves.back() : mesh_.twins[runs_[run].halves.front()];
            };
            Loop loop;
            std::map<Index, std::size_t> places;
            auto& loops = loopsOf_[regions_.regionOf[first / 3]];
            const Index start = firstHalf(first);
            Index half = start;
            do {
                // An outline that touches itself becomes several, which each pass a corner only once.
                const Index corner = mesh_.From(half);
                if (const auto seen = places.find(corner); seen != places.end()) {
                    const std::size_t from = seen->second;
                    loops.emplace_back(loop.begin() + static_cast<std::ptrdiff_t>(from), loop.end());
                    loop.resize(from);
                    std::erase_if(places, [from](const auto& place) { return place.second >= from; });
                }
                places[corner] = loop.size();
                const auto [run, forward] = runOf_[half];
                loop.push_back({run, forward});
                for (const Index part : runs_[run].halves) {
                    used[forward ? part : mesh_.twins[part]] = 1;
                }
                half = Following(lastHalf(half));
            } while (half != start);
            loops.push_back(std::move(loop));
        }
    }

    static void Reverse(Loop& loop) {
        std::reverse(loop.begin(), loop.end());
        for (auto& step : loop) {
            step.forward = !step.forward;
        }
    }

    /// The corners of the mesh along a loop. The first one is repeated at the end.
    [[nodiscard]] std::vector<Index> CornersOf(const Loop& loop) const {
        std::vector<Index> corners;
        for (const auto& [run, forward] : loop) {
            const auto& halves = runs_[run].halves;
            for (std::size_t i = 0; i < halves.size(); ++i) {
                corners.push_back(forward ? mesh_.From(halves[i]) : mesh_.To(halves[halves.size() - 1 - i]));
            }
        }
        corners.push_back(corners.front());
        return corners;
    }

    std::optional<Layout> Plan(std::size_t round) {
        const RoundRegion& region = regions_.rounds[round];
        Layout layout;
        layout.loops = loopsOf_[flatCount_ + round];
        if (region.inward) {
            std::for_each(layout.loops.begin(), layout.loops.end(), Reverse);
        }
        std::vector<gp_Ax3> places{region.surface.place};
        if (region.surface.kind == Kind::Sphere) {
            // A ball can be laid out around any axis. Good ones have a circle around them.
            const gp_Pnt middle = region.surface.place.Location();
            places.clear();
            const auto add = [&](const gp_Vec& axis) {
                const gp_Dir z(axis);
                const gp_Dir x = std::abs(z.X()) < 0.9 ? gp_Dir(1, 0, 0) : gp_Dir(0, 1, 0);
                places.emplace_back(middle, z, gp_Dir(gp_Vec(x) - gp_Vec(z) * z.Dot(x)));
            };
            for (const auto& loop : layout.loops) {
                if (const auto circle = Handle(Geom_Circle)::DownCast(runs_[loop.front().run].curve); !circle.IsNull() && loop.size() == 1) {
                    gp_Vec axis(circle->Position().Direction());
                    add(axis.X() + axis.Y() + axis.Z() < 0.0 ? -axis : axis);
                }
            }
            for (const auto& axis : {gp_Vec(0, 0, 1), gp_Vec(1, 0, 0), gp_Vec(0, 1, 0), gp_Vec(1, 1, 0), gp_Vec(1, -1, 0), gp_Vec(1, 0, 1),
                                     gp_Vec(1, 0, -1), gp_Vec(0, 1, 1), gp_Vec(0, 1, -1), gp_Vec(1, 1, 1), gp_Vec(-1, 1, 1),
                                     gp_Vec(1, -1, 1), gp_Vec(1, 1, -1)}) {
                add(axis);
            }
        }
        for (const auto& place : places) {
            layout.surface = region.surface;
            layout.surface.place = place;
            if (Arrange(layout, static_cast<Index>(flatCount_ + round))) {
                return layout;
            }
        }
        return std::nullopt;
    }

    /// Which poles of a ball, or whether the tip of a cone, lie in a region. Nothing when an outline
    /// comes too close to one.
    [[nodiscard]] std::optional<std::vector<double>> PolesIn(const Layout& layout, Index region) const {
        const RoundSurface& surface = layout.surface;
        std::vector<std::pair<double, gp_Pnt>> candidates;
        const gp_Vec axis(surface.place.Direction());
        if (surface.kind == Kind::Sphere) {
            candidates = {{-std::numbers::pi / 2.0, surface.place.Location().Translated(axis * -surface.radius)},
                          {std::numbers::pi / 2.0, surface.place.Location().Translated(axis * surface.radius)}};
        } else if (surface.kind == Kind::Cone) {
            candidates = {{-surface.radius / std::sin(surface.second),
                           surface.place.Location().Translated(axis * (-surface.radius / std::tan(surface.second)))}};
        }
        std::vector<double> inside;
        for (const auto& [v, pole] : candidates) {
            for (const auto& loop : layout.loops) {
                const auto corners = CornersOf(loop);
                for (std::size_t i = 0; i + 1 < corners.size(); ++i) {
                    const double least = surface.kind == Kind::Sphere ? 0.1 * surface.radius : 4.0 * tolerance_;
                    const gp_Vec side(points_[corners[i]], points_[corners[i + 1]]);
                    const gp_Vec to(points_[corners[i]], pole);
                    const double along = std::clamp(to.Dot(side) / std::max(side.SquareMagnitude(), 1.0e-30), 0.0, 1.0);
                    if ((to - side * along).Magnitude() < least) {
                        return std::nullopt;
                    }
                }
            }
            for (Index t = 0; t < mesh_.corners.size(); ++t) {
                if (regions_.regionOf[t] != region) {
                    continue;
                }
                const auto& [a, b, c] = mesh_.corners[t];
                bool hit = false;
                if (surface.kind == Kind::Cone) {
                    hit = std::min({pole.Distance(points_[a]), pole.Distance(points_[b]), pole.Distance(points_[c])}) <=
                          4.0 * tolerance_;
                } else {
                    const gp_Pnt middle = surface.place.Location();
                    const gp_Vec ray(middle, pole);
                    const gp_Vec x(middle, points_[a]);
                    const gp_Vec y(middle, points_[b]);
                    const gp_Vec z(middle, points_[c]);
                    const double all = x.DotCross(y, z);
                    const double slack = -1.0e-9 * std::abs(all);
                    const double side = all < 0.0 ? -1.0 : 1.0;
                    hit = side * ray.DotCross(y, z) >= slack && side * x.DotCross(ray, z) >= slack && side * x.DotCross(y, ray) >= slack;
                }
                if (hit) {
                    inside.push_back(v);
                    break;
                }
            }
        }
        return inside;
    }

    bool Arrange(Layout& layout, Index region) {
        const RoundSurface& surface = layout.surface;
        const auto poles = PolesIn(layout, region);
        if (!poles) {
            return false;
        }
        struct Turns {
            std::vector<Index> corners;
            std::array<std::vector<double>, 2> at; // Both coordinates, without jumps
            std::array<int, 2> turns{0, 0};
        };
        std::vector<Turns> all;
        for (const auto& loop : layout.loops) {
            Turns t;
            t.corners = CornersOf(loop);
            for (const Index p : t.corners) {
                const auto [u, v] = surface.Coordinates(points_[p]);
                t.at[0].push_back(surface.Turns(0) && !t.at[0].empty() ? Unwrapped(u, t.at[0].back()) : u);
                t.at[1].push_back(surface.Turns(1) && !t.at[1].empty() ? Unwrapped(v, t.at[1].back()) : v);
            }
            for (std::size_t k = 0; k < 2; ++k) {
                t.turns[k] = !surface.Turns(k) ? 0 : static_cast<int>(std::lround((t.at[k].back() - t.at[k].front()) / kTurn));
            }
            all.push_back(std::move(t));
        }
        const auto turning = [&all](std::size_t k) {
            return std::count_if(all.begin(), all.end(), [k](const Turns& t) { return t.turns[k] != 0; });
        };
        layout.full = all.empty() && (surface.kind == Kind::Sphere || surface.kind == Kind::Torus);
        if (layout.full) {
            return true;
        }
        if (all.empty() || (turning(0) > 0 && turning(1) > 0)) {
            return false;
        }
        const std::size_t k = turning(1) > 0 ? 1 : 0;
        layout.around = static_cast<int>(k);
        const auto ends = static_cast<std::size_t>(turning(k)) + poles->size();
        layout.hasSeam = ends > 0;
        if (!layout.hasSeam) {
            return true;
        }
        if (ends != 2) {
            return false;
        }
        std::array<bool, 2> filled{false, false};
        for (std::size_t i = 0; i < all.size(); ++i) {
            if (all[i].turns[k] == 0) {
                continue;
            }
            const std::size_t end = all[i].turns[k] == 1 ? 0 : 1;
            if (std::abs(all[i].turns[k]) != 1 || filled[end]) {
                return false;
            }
            filled[end] = true;
            layout.ends[end].loop = i;
        }
        for (const double pole : *poles) {
            const std::size_t end = pole < 0.0 ? 0 : 1; // The lower one belongs to the loop that turns forward.
            if (filled[end]) {
                return false;
            }
            filled[end] = true;
            layout.ends[end] = {};
            layout.ends[end].pole = pole;
        }

        // A place for the seam: at a corner that is there anyway, or else at an even angle
        std::vector<double> tries;
        for (const auto& end : layout.ends) {
            if (end.loop) {
                for (const auto& [run, forward] : layout.loops[*end.loop]) {
                    if (!runs_[run].closed) {
                        const auto at = surface.Coordinates(points_[mesh_.From(runs_[run].halves.front())]);
                        tries.push_back(k == 0 ? at.first : at.second);
                    }
                }
            }
        }
        for (int i = 0; i < 72; ++i) {
            tries.push_back(i * kTurn / 72.0);
        }
        // A seam that only touches a hole, or leaves an outline at a small angle, seems to cross it. So the
        // places with the most room come first.
        std::vector<std::pair<double, double>> places;
        for (const double seam : tries) {
            double steepest = 1.0;
            for (const auto& t : all) {
                steepest = std::max(steepest, SteepnessAt(t.corners, t.at[k], t.turns[k] != 0, k, seam, surface));
            }
            places.emplace_back(std::round(steepest * 10.0), seam);
        }
        std::stable_sort(places.begin(), places.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        for (const auto& [steepness, seam] : places) {
            const auto crossings = [&](const Turns& t) {
                int count = 0;
                for (std::size_t i = 0; i + 1 < t.at[k].size(); ++i) {
                    const double from = t.at[k][i] - Unwrapped(seam, t.at[k][i]);
                    const double to = t.at[k][i + 1] - t.at[k][i] + from;
                    count += (from <= 0.0) != (to <= 0.0) ? 1 : 0;
                }
                return count;
            };
            bool free = true;
            for (const auto& t : all) {
                free = free && crossings(t) == (t.turns[k] == 0 ? 0 : 1);
            }
            if (!free) {
                continue;
            }
            layout.seam = seam;
            bool met = true;
            for (auto& end : layout.ends) {
                met = met && (!end.loop || MeetLoop(layout, end));
            }
            if (met) {
                for (const auto& end : layout.ends) {
                    if (end.at) {
                        runs_[end.run].breaks.push_back(*end.at);
                    }
                }
                return true;
            }
        }
        return false;
    }

    /// How much longer the outline is than its way around where it meets the seam. Very large where the seam
    /// comes too close to a loop that it does not have to meet.
    [[nodiscard]] double SteepnessAt(const std::vector<Index>& corners, const std::vector<double>& at, bool meets, std::size_t k, double seam,
                                     const RoundSurface& surface) const {
        constexpr double kRoom = 0.03;
        constexpr double kMost = 1.0e6;
        double steepest = 1.0;
        for (std::size_t i = 0; i + 1 < at.size(); ++i) {
            const double from = at[i] - Unwrapped(seam, at[i]);
            const double to = at[i + 1] - at[i] + from;
            if (std::min(from, to) > kRoom || std::max(from, to) < -kRoom) {
                continue;
            }
            if (!meets) {
                return kMost;
            }
            const gp_Pnt a = points_[corners[i]];
            const gp_Pnt b = points_[corners[i + 1]];
            const double away = gp_Vec(surface.place.Location(), a).Crossed(gp_Vec(surface.place.Direction())).Magnitude();
            const double around = std::abs(to - from) * (k == 0 ? away : surface.second);
            steepest = std::max(steepest, std::min(kMost, a.Distance(b) / std::max(around, 1.0e-12)));
        }
        return steepest;
    }

    /// Finds where the seam ends on a loop.
    bool MeetLoop(const Layout& layout, Layout::End& end) const {
        const auto from = [&](const gp_Pnt& p) {
            const auto at = layout.surface.Coordinates(p);
            const double value = layout.around == 0 ? at.first : at.second;
            return value - Unwrapped(layout.seam, value);
        };
        end.at.reset();
        end.corner = kNone;
        for (const auto& [index, forward] : layout.loops[*end.loop]) {
            const auto& run = runs_[index];
            if (!run.closed) {
                const Index corner = mesh_.From((forward ? run.halves.front() : mesh_.twins[run.halves.back()]));
                // A cone can have its place at its tip, so the distance around it follows from the corner.
                const gp_Vec to(layout.surface.place.Location(), points_[corner]);
                const double away = layout.around == 0 ? to.Crossed(gp_Vec(layout.surface.place.Direction())).Magnitude() : layout.surface.radius;
                if (std::abs(from(points_[corner])) * away < tolerance_) {
                    end.corner = corner;
                    return true;
                }
            }
        }
        for (const auto& [index, forward] : layout.loops[*end.loop]) {
            const auto& run = runs_[index];
            const std::size_t count = 8 * run.halves.size() + 8;
            const auto place = [&](std::size_t i) {
                return run.first + (run.last - run.first) * static_cast<double>(i) / static_cast<double>(count);
            };
            for (std::size_t i = 0; i < count; ++i) {
                double low = place(i);
                double high = place(i + 1);
                double atLow = from(run.curve->Value(low));
                const double atHigh = from(run.curve->Value(high));
                if ((atLow <= 0.0) == (atHigh <= 0.0) || std::abs(atHigh - atLow) > 2.0) {
                    continue;
                }
                for (int round = 0; round < 60; ++round) {
                    const double middle = 0.5 * (low + high);
                    const double at = from(run.curve->Value(middle));
                    ((at <= 0.0) == (atLow <= 0.0) ? low : high) = middle;
                    atLow = low == middle ? at : atLow;
                }
                end.run = index;
                end.at = 0.5 * (low + high);
                const gp_Pnt p = run.curve->Value(*end.at);
                // Too short a piece beside a corner would only make trouble.
                return run.closed || (p.Distance(run.curve->Value(run.first)) > 20.0 * tolerance_ &&
                                      p.Distance(run.curve->Value(run.last)) > 20.0 * tolerance_);
            }
        }
        return false;
    }

    TopoDS_Vertex VertexAt(const gp_Pnt& p, double tolerance) const {
        TopoDS_Vertex vertex;
        builder_.MakeVertex(vertex, p, std::max(tolerance, Precision::Confusion()));
        return vertex;
    }

    const TopoDS_Vertex& CornerVertex(Index p) {
        if (vertices_[p].IsNull()) {
            vertices_[p] = VertexAt(points_[p], 0.0);
        }
        return vertices_[p];
    }

    /// Makes the edges of a run.
    void Cut(SharedRun& run) {
        std::sort(run.breaks.begin(), run.breaks.end());
        std::vector<double> places;
        for (const double at : run.breaks) {
            if (places.empty() || run.curve->Value(at).Distance(run.curve->Value(places.back())) > tolerance_) {
                places.push_back(at);
            }
        }
        std::vector<std::pair<double, TopoDS_Vertex>> ends;
        const double tolerance = std::max(1.05 * run.deviation, Precision::Confusion());
        for (const double at : places) {
            ends.emplace_back(at, VertexAt(run.curve->Value(at), tolerance));
        }
        if (run.closed) {
            if (ends.empty()) {
                ends.emplace_back(run.first, VertexAt(run.curve->Value(run.first), tolerance));
            }
            ends.emplace_back(ends.front().first + run.last - run.first, ends.front().second);
        } else {
            ends.insert(ends.begin(), {run.first, CornerVertex(mesh_.From(run.halves.front()))});
            ends.emplace_back(run.last, CornerVertex(mesh_.To(run.halves.back())));
        }
        for (std::size_t i = 0; i + 1 < ends.size(); ++i) {
            Piece piece;
            std::tie(piece.first, piece.from) = ends[i];
            std::tie(piece.last, piece.to) = ends[i + 1];
            builder_.MakeEdge(piece.edge, run.curve, tolerance);
            builder_.Add(piece.edge, piece.from.Oriented(TopAbs_FORWARD));
            builder_.Add(piece.edge, piece.to.Oriented(TopAbs_REVERSED));
            builder_.Range(piece.edge, piece.first, piece.last);
            for (const auto& [vertex, at] : {std::pair{piece.from, piece.first}, {piece.to, piece.last}}) {
                double reach = std::max(tolerance, 1.05 * BRep_Tool::Pnt(vertex).Distance(run.curve->Value(at)));
                for (const Index region : run.regions) {
                    reach = std::max(reach, 1.05 * DistanceTo(region, BRep_Tool::Pnt(vertex)));
                }
                builder_.UpdateVertex(vertex, reach);
            }
            run.pieces.push_back(std::move(piece));
        }
    }

    [[nodiscard]] std::vector<OrientedPiece> PiecesOf(const Loop& loop) const {
        std::vector<OrientedPiece> pieces;
        for (const auto& [run, forward] : loop) {
            const auto& all = runs_[run].pieces;
            for (std::size_t i = 0; i < all.size(); ++i) {
                pieces.push_back({&all[forward ? i : all.size() - 1 - i], forward});
            }
        }
        return pieces;
    }

    TopoDS_Face FlatFace(std::size_t index) {
        const FlatRegion& region = regions_.flats[index];
        TopoDS_Face face;
        builder_.MakeFace(face, new Geom_Plane(region.origin, gp_Dir(region.normal)), Precision::Confusion());
        for (const auto& loop : loopsOf_[index]) {
            TopoDS_Wire wire;
            builder_.MakeWire(wire);
            for (const auto& [piece, forward] : PiecesOf(loop)) {
                builder_.Add(wire, piece->edge.Oriented(forward ? TopAbs_FORWARD : TopAbs_REVERSED));
            }
            wire.Closed(true);
            builder_.Add(face, wire);
        }
        return face;
    }

    /// Lays an edge out flat on a surface. Returns where it ends.
    std::pair<double, double> LayOut(const Piece& piece, bool forward, std::pair<double, double> start, const Layout& layout,
                                     const Handle(Geom_Surface)& surface, std::vector<gp_Pnt2d>& outline) {
        constexpr int kFirstCount = 32;
        constexpr int kMostCount = 256;
        const auto from = start;
        const std::size_t before = outline.size();
        for (int count = kFirstCount;; count *= 2) {
            start = from;
            outline.resize(before);
            if (LayOutWith(count, count == kMostCount, piece, forward, start, layout, surface, outline)) {
                return start;
            }
        }
    }

    /// The same with a number of places along the edge. False when these are too few.
    bool LayOutWith(int count, bool isLast, const Piece& piece, bool forward, std::pair<double, double>& start, const Layout& layout,
                    const Handle(Geom_Surface)& surface, std::vector<gp_Pnt2d>& outline) {
        double first = 0.0;
        double last = 0.0;
        const Handle(Geom_Curve) curve = BRep_Tool::Curve(piece.edge, first, last);
        std::vector<gp_Pnt2d> places(count + 1);
        double away = 0.0; // How far the edge is from the surface anyway
        for (int i = 0; i <= count; ++i) {
            const int at = forward ? i : count - i;
            const double t = piece.first + (piece.last - piece.first) * at / count;
            const gp_Pnt spot = curve->Value(t);
            away = std::max(away, std::abs(layout.surface.Distance(spot)));
            auto [u, v] = layout.surface.Coordinates(spot);
            u = layout.surface.Turns(0) ? Unwrapped(u, start.first) : u;
            v = layout.surface.Turns(1) ? Unwrapped(v, start.second) : v;
            start = {u, v};
            places[static_cast<std::size_t>(at)] = {u, v};
            outline.emplace_back(u, v);
        }
        const double length = piece.last - piece.first;
        const gp_Vec2d along = gp_Vec2d(places.front(), places.back()) / length;
        Handle(Geom2d_Curve) flat;
        double deviation = 0.0;
        const auto measure = [&]() {
            deviation = 0.0;
            for (int i = 0; i <= 4 * count; ++i) {
                const double t = piece.first + length * i / (4 * count);
                const gp_Pnt2d uv = flat->Value(t);
                deviation = std::max(deviation, surface->Value(uv.X(), uv.Y()).Distance(curve->Value(t)));
            }
        };
        if (std::abs(along.Magnitude() - 1.0) < 1.0e-5) {
            const gp_Dir2d direction(along);
            const gp_Pnt2d middle((places.front().X() + places.back().X()) / 2.0, (places.front().Y() + places.back().Y()) / 2.0);
            flat = new Geom2d_Line(middle.Translated(gp_Vec2d(direction) * (-0.5 * (piece.first + piece.last))), direction);
            measure();
        }
        if (flat.IsNull() || deviation > std::max(0.2 * tolerance_, 1.01 * away)) {
            const Handle(NCollection_HArray1<gp_Pnt2d>) through = new NCollection_HArray1<gp_Pnt2d>(1, count + 1);
            const Handle(NCollection_HArray1<double>) at = new NCollection_HArray1<double>(1, count + 1);
            for (int i = 0; i <= count; ++i) {
                through->SetValue(i + 1, places[static_cast<std::size_t>(i)]);
                at->SetValue(i + 1, piece.first + length * i / count);
            }
            Geom2dAPI_Interpolate spline(through, at, false, 1.0e-9);
            spline.Perform();
            if (!spline.IsDone()) {
                return true;
            }
            flat = spline.Curve();
            measure();
            if (deviation > std::max(0.1 * tolerance_, 1.01 * away) && !isLast) {
                return false;
            }
        }
        builder_.UpdateEdge(piece.edge, flat, surface, TopLoc_Location(), std::max(2.0 * deviation, Precision::Confusion()));
        return true;
    }

    TopoDS_Face RoundFace(std::size_t index, const Layout& layout) {
        const RoundRegion& region = regions_.rounds[index];
        const Handle(Geom_Surface) surface = layout.surface.Make();
        TopoDS_Face face;
        if (layout.full) {
            face = BRepBuilderAPI_MakeFace(surface, Precision::Confusion()).Face();
        } else {
            builder_.MakeFace(face, surface, Precision::Confusion());
            std::vector<char> done(layout.loops.size(), 0);
            std::array<double, 2> low{-1.0e100, -1.0e100};
            std::array<double, 2> high{1.0e100, 1.0e100};
            if (layout.hasSeam) {
                AddSeamed(face, layout, surface);
                for (const auto& end : layout.ends) {
                    if (end.loop) {
                        done[*end.loop] = 1;
                    }
                }
                const auto k = static_cast<std::size_t>(layout.around);
                low[k] = layout.seam;
                high[k] = layout.seam + kTurn;
            } else if (!AddOuter(face, layout, surface, done, low, high)) {
                bad_[flatCount_ + index] = 1;
                return face;
            }
            for (std::size_t i = 0; i < done.size(); ++i) {
                if (done[i] == 0) {
                    AddHole(face, layout, surface, layout.loops[i], low, high);
                }
            }
        }
        if (region.inward) {
            face.Reverse();
        }
        return face;
    }

    void AddWire(TopoDS_Face& face, const std::vector<OrientedPiece>& pieces) const {
        TopoDS_Wire wire;
        builder_.MakeWire(wire);
        for (const auto& [piece, forward] : pieces) {
            builder_.Add(wire, piece->edge.Oriented(forward ? TopAbs_FORWARD : TopAbs_REVERSED));
        }
        wire.Closed(true);
        builder_.Add(face, wire);
    }

    /// The outline of a loop on the flat layout, without changing anything
    [[nodiscard]] std::vector<gp_Pnt2d> OutlineOf(const Layout& layout, const std::vector<OrientedPiece>& pieces) const {
        std::vector<gp_Pnt2d> outline;
        for (const auto& [piece, forward] : pieces) {
            double first = 0.0;
            double last = 0.0;
            const Handle(Geom_Curve) curve = BRep_Tool::Curve(piece->edge, first, last);
            for (int i = 0; i <= 32; ++i) {
                const double t = forward ? first + (last - first) * i / 32 : last - (last - first) * i / 32;
                auto [u, v] = layout.surface.Coordinates(curve->Value(t));
                if (!outline.empty()) {
                    u = layout.surface.Turns(0) ? Unwrapped(u, outline.back().X()) : u;
                    v = layout.surface.Turns(1) ? Unwrapped(v, outline.back().Y()) : v;
                }
                outline.emplace_back(u, v);
            }
        }
        return outline;
    }

    bool AddOuter(TopoDS_Face& face, const Layout& layout, const Handle(Geom_Surface)& surface, std::vector<char>& done,
                  std::array<double, 2>& low, std::array<double, 2>& high) {
        for (std::size_t i = 0; i < layout.loops.size(); ++i) {
            const auto pieces = PiecesOf(layout.loops[i]);
            const auto outline = OutlineOf(layout, pieces);
            double area = 0.0;
            for (std::size_t p = 0; p < outline.size(); ++p) {
                const auto& a = outline[p];
                const auto& b = outline[(p + 1) % outline.size()];
                area += (a.X() - outline[0].X()) * (b.Y() - outline[0].Y()) - (b.X() - outline[0].X()) * (a.Y() - outline[0].Y());
            }
            if (area <= 0.0) {
                continue;
            }
            std::pair<double, double> at{outline.front().X(), outline.front().Y()};
            std::vector<gp_Pnt2d> laid;
            for (const auto& [piece, forward] : pieces) {
                at = LayOut(*piece, forward, at, layout, surface, laid);
            }
            low = {1.0e100, 1.0e100};
            high = {-1.0e100, -1.0e100};
            for (const auto& p : laid) {
                low = {std::min(low[0], p.X()), std::min(low[1], p.Y())};
                high = {std::max(high[0], p.X()), std::max(high[1], p.Y())};
            }
            AddWire(face, pieces);
            done[i] = 1;
            return true;
        }
        return false;
    }

    void AddHole(TopoDS_Face& face, const Layout& layout, const Handle(Geom_Surface)& surface, const Loop& loop,
                 const std::array<double, 2>& low, const std::array<double, 2>& high) {
        const auto pieces = PiecesOf(loop);
        const auto outline = OutlineOf(layout, pieces);
        gp_XY middle;
        for (const auto& p : outline) {
            middle += p.XY() / static_cast<double>(outline.size());
        }
        // Into the part of the layout that the outer outline covers
        const auto shift = [&](std::size_t k, double value) {
            return layout.surface.Turns(k) && low[k] > -1.0e99 ? Unwrapped(value, 0.5 * (low[k] + high[k])) - value : 0.0;
        };
        std::pair<double, double> at{outline.front().X() + shift(0, middle.X()), outline.front().Y() + shift(1, middle.Y())};
        std::vector<gp_Pnt2d> laid;
        for (const auto& [piece, forward] : pieces) {
            at = LayOut(*piece, forward, at, layout, surface, laid);
        }
        AddWire(face, pieces);
    }

    /// The outer outline of a face that goes all the way around: along one end, over the seam, back
    /// along the other end, and over the seam again.
    void AddSeamed(TopoDS_Face& face, const Layout& layout, const Handle(Geom_Surface)& surface) {
        TopoDS_Wire wire;
        builder_.MakeWire(wire);
        const int k = layout.around;
        const auto place = [k](double around, double along) { return k == 0 ? std::pair{around, along} : std::pair{along, around}; };
        const auto alongOf = [k](const std::pair<double, double>& at) { return k == 0 ? at.second : at.first; };
        std::array<TopoDS_Vertex, 2> corners;
        std::array<double, 2> along{};
        for (std::size_t e = 0; e < 2; ++e) {
            const auto& end = layout.ends[e];
            if (!end.loop) {
                along[e] = end.pole;
                continue;
            }
            auto pieces = PiecesOf(layout.loops[*end.loop]);
            const gp_Pnt wanted = end.corner != kNone ? points_[end.corner] : runs_[end.run].curve->Value(*end.at);
            const auto first = std::min_element(pieces.begin(), pieces.end(), [&](const auto& a, const auto& b) {
                return BRep_Tool::Pnt(a.Start()).Distance(wanted) < BRep_Tool::Pnt(b.Start()).Distance(wanted);
            });
            std::rotate(pieces.begin(), first, pieces.end());
            corners[e] = pieces.front().Start();
            const auto on = layout.surface.Coordinates(BRep_Tool::Pnt(corners[e]));
            along[e] = alongOf(on);
            if (layout.surface.kind == Kind::Torus && e == 1) {
                // The face lies above the loop that turns forward, or below it when the seam goes the other way.
                along[1] = Unwrapped(along[1], along[0] + (k == 0 ? 1.0 : -1.0) * std::numbers::pi);
            }
            std::pair<double, double> at = place(layout.seam + (e == 0 ? 0.0 : kTurn), along[e]);
            std::vector<gp_Pnt2d> laid;
            for (const auto& [piece, forward] : pieces) {
                at = LayOut(*piece, forward, at, layout, surface, laid);
                builder_.Add(wire, piece->edge.Oriented(forward ? TopAbs_FORWARD : TopAbs_REVERSED));
            }
        }
        for (std::size_t e = 0; e < 2; ++e) {
            if (layout.ends[e].loop) {
                continue;
            }
            corners[e] = VertexAt(surface->Value(layout.seam, along[e]), Precision::Confusion());
            TopoDS_Edge pole;
            builder_.MakeEdge(pole);
            builder_.UpdateEdge(pole, new Geom2d_Line(gp_Pnt2d(0.0, along[e]), gp_Dir2d(1.0, 0.0)), surface, TopLoc_Location(),
                                Precision::Confusion());
            builder_.Add(pole, corners[e].Oriented(TopAbs_FORWARD));
            builder_.Add(pole, corners[e].Oriented(TopAbs_REVERSED));
            builder_.Range(pole, layout.seam, layout.seam + kTurn);
            builder_.Degenerated(pole, true);
            builder_.Add(wire, pole.Oriented(e == 0 ? TopAbs_FORWARD : TopAbs_REVERSED));
        }
        Handle(Geom_Curve) line = k == 0 ? surface->UIso(layout.seam) : surface->VIso(layout.seam);
        if (const auto trimmed = Handle(Geom_TrimmedCurve)::DownCast(line); !trimmed.IsNull()) {
            line = trimmed->BasisCurve();
        }
        const bool up = along[1] > along[0];
        const double bottom = std::min(along[0], along[1]);
        const double top = std::max(along[0], along[1]);
        TopoDS_Edge seam;
        builder_.MakeEdge(seam, line, Precision::Confusion());
        const auto flat = [&](double around) -> Handle(Geom2d_Curve) {
            return k == 0 ? new Geom2d_Line(gp_Pnt2d(around, 0.0), gp_Dir2d(0.0, 1.0))
                          : new Geom2d_Line(gp_Pnt2d(0.0, around), gp_Dir2d(1.0, 0.0));
        };
        const auto near = flat(layout.seam);
        const auto far = flat(layout.seam + kTurn);
        builder_.UpdateEdge(seam, up ? far : near, up ? near : far, surface, TopLoc_Location(), Precision::Confusion());
        builder_.Continuity(seam, surface, surface, TopLoc_Location(), TopLoc_Location(), GeomAbs_CN);
        builder_.Add(seam, corners[up ? 0 : 1].Oriented(TopAbs_FORWARD));
        builder_.Add(seam, corners[up ? 1 : 0].Oriented(TopAbs_REVERSED));
        builder_.Range(seam, bottom, top);
        for (std::size_t e = 0; e < 2; ++e) {
            builder_.UpdateVertex(corners[e], std::max(BRep_Tool::Tolerance(corners[e]),
                                                       1.05 * BRep_Tool::Pnt(corners[e]).Distance(line->Value(along[e]))));
        }
        builder_.Add(wire, seam.Oriented(up ? TopAbs_FORWARD : TopAbs_REVERSED));
        builder_.Add(wire, seam.Oriented(up ? TopAbs_REVERSED : TopAbs_FORWARD));
        wire.Closed(true);
        builder_.Add(face, wire);
    }

    [[nodiscard]] TopoDS_Shape Assemble(const std::vector<TopoDS_Face>& faces) const {
        std::vector<int> partOf(faces.size(), 0);
        for (std::size_t t = 0; t < regions_.regionOf.size(); ++t) {
            partOf[regions_.regionOf[t]] = mesh_.parts[t];
        }
        std::vector<TopoDS_Shell> shells(owners_.size());
        for (auto& shell : shells) {
            builder_.MakeShell(shell);
        }
        for (std::size_t i = 0; i < faces.size(); ++i) {
            builder_.Add(shells[static_cast<std::size_t>(partOf[i])], faces[i]);
        }
        std::vector<TopoDS_Solid> solids(owners_.size());
        for (std::size_t part = 0; part < owners_.size(); ++part) {
            shells[part].Closed(true);
            if (owners_[part] < 0) {
                builder_.MakeSolid(solids[part]);
                builder_.Add(solids[part], shells[part]);
            }
        }
        for (std::size_t part = 0; part < owners_.size(); ++part) {
            if (owners_[part] >= 0) {
                builder_.Add(solids[static_cast<std::size_t>(owners_[part])], shells[part]);
            }
        }
        std::erase_if(solids, [](const TopoDS_Solid& solid) { return solid.IsNull(); });
        if (solids.size() == 1) {
            return solids.front();
        }
        TopoDS_Compound all;
        builder_.MakeCompound(all);
        for (const auto& solid : solids) {
            builder_.Add(all, solid);
        }
        return all;
    }

    /// A round face that was laid out wrong covers the rest of its surface instead.
    void CheckAreas(const std::vector<TopoDS_Face>& faces) {
        std::vector<double> areas(faces.size(), 0.0);
        for (Index t = 0; t < mesh_.corners.size(); ++t) {
            areas[regions_.regionOf[t]] += mesh_.AreaVector(t).Magnitude();
        }
        for (std::size_t i = flatCount_; i < faces.size(); ++i) {
            GProp_GProps properties;
            BRepGProp::SurfaceProperties(faces[i], properties);
            const double ratio = properties.Mass() / areas[i];
            if (!(ratio > accuracy_.leastArea && ratio < accuracy_.mostArea)) {
                bad_[i] = 1;
            }
        }
    }

    const ClosedMesh& mesh_;
    const MixedRegions& regions_;
    const std::vector<int>& owners_;
    RoundAccuracy accuracy_;
    double tolerance_;
    std::vector<gp_Pnt> points_; // The corners of the mesh, moved to where their surfaces meet
    std::size_t flatCount_;
    std::vector<char> bad_;
    std::vector<TopoDS_Vertex> vertices_;
    std::vector<SharedRun> runs_;
    std::vector<Step> runOf_; // Of each half-edge on an outline
    std::vector<std::vector<Loop>> loopsOf_;
    BRep_Builder builder_;
};

} // namespace

RoundSolid BuildRoundSolid(const ClosedMesh& mesh, const MixedRegions& regions, const std::vector<int>& owners,
                           const RoundAccuracy& accuracy) {
    return RoundBuilder(mesh, regions, owners, accuracy).Run();
}

} // namespace spark3d::kernel
