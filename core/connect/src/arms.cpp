#include "arms.hpp"

#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepBuilderAPI_MakeSolid.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>
#include <Geom_BSplineSurface.hxx>
#include <NCollection_Array1.hxx>
#include <NCollection_Array2.hxx>
#include <ShapeFix_Shell.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Solid.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Pln.hxx>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spark3d::connect {
namespace {

constexpr double kPi = std::numbers::pi;

gp_Pnt ToPoint(const Vec3& p) { return {p.x, p.y, p.z}; }
gp_Dir ToDirection(const Vec3& p) { return {p.x, p.y, p.z}; }

std::vector<Vec2> SeenFrom(const Frame& f, const std::vector<Vec3>& points) {
    std::vector<Vec2> out;
    for (const auto& p : points) {
        out.push_back({Dot(p - f.at, f.x), Dot(p - f.at, f.y)});
    }
    return out;
}

double AngleOf(const Vec2& p) {
    const double a = std::atan2(p.v, p.u);
    return a < -1.0e-9 ? a + 2.0 * kPi : a;
}

/// How far the outline is away from the origin in a direction. The nearest crossing counts. 0 without one.
double Reach(const std::vector<Vec2>& outline, double angle) {
    const double c = std::cos(angle), s = std::sin(angle);
    double nearest = 0.0;
    for (std::size_t k = 0; k < outline.size(); ++k) {
        const Vec2 &a = outline[k], &b = outline[(k + 1) % outline.size()];
        const double ha = a.v * c - a.u * s, hb = b.v * c - b.u * s;
        if ((ha > 0.0) == (hb > 0.0)) {
            continue;
        }
        const double t = ha / (ha - hb);
        const double along = (a.u + (b.u - a.u) * t) * c + (a.v + (b.v - a.v) * t) * s;
        if (along > 0.0 && (nearest == 0.0 || along < nearest)) {
            nearest = along;
        }
    }
    return nearest;
}

/// The foot of a round arm: its edge in evenly spread directions, and its corners where it has some.
std::vector<Vec2> RoundFoot(const Terminal& t, const Frame& f) {
    const auto border = SeenFrom(f, t.border);
    const double step = 2.0 * kPi / kRingPoints;
    std::vector<Vec2> ring;
    for (int k = 0; k < kRingPoints; ++k) {
        const double distant = Reach(border, step * k);
        ring.push_back({(distant > 0.0 ? distant : t.reach) * std::cos(step * k), (distant > 0.0 ? distant : t.reach) * std::sin(step * k)});
    }
    std::vector<char> taken(kRingPoints, 0);
    for (const auto& corner : SeenFrom(f, t.sharp)) {
        const double angle = AngleOf(corner), distant = std::hypot(corner.u, corner.v);
        const auto k = static_cast<std::size_t>(std::lround(angle / step)) % kRingPoints;
        const double seen = Reach(border, angle);
        if (taken[k] == 0 && (seen == 0.0 || distant <= seen * (1.0 + 1.0e-6))) {
            ring[k] = corner;
            taken[k] = 1;
        }
    }
    return ring;
}

std::vector<Vec2> Rectangle(double thick, double wide) {
    return {{thick, wide}, {-thick, wide}, {-thick, -wide}, {thick, -wide}};
}

/// The foot of an arm with four sides: the corners of a rectangle that lies as the arm does, or else the
/// largest rectangle within the foot that does. So the arm never has to twist.
std::vector<Vec2> FlatFoot(const Terminal& t, const Frame& f) {
    if (t.isRectangle) {
        auto foot = SeenFrom(f, {t.corners.begin(), t.corners.end()});
        std::sort(foot.begin(), foot.end(), [](const Vec2& a, const Vec2& b) { return AngleOf(a) < AngleOf(b); });
        const double side = std::atan2(foot[1].v - foot[0].v, foot[1].u - foot[0].u);
        if (std::abs(side - 0.5 * kPi * std::round(side / (0.5 * kPi))) < 0.2) {
            // Each corner of the arm belongs to the nearest one of the foot.
            const auto usual = Rectangle(1.0, 1.0);
            const auto apart = [&](std::size_t turn) {
                double sum = 0.0;
                for (std::size_t k = 0; k < 4; ++k) {
                    const auto& p = foot[(k + turn) % 4];
                    sum -= (p.u * usual[k].u + p.v * usual[k].v) / std::max(std::hypot(p.u, p.v), 1.0e-12);
                }
                return sum;
            };
            std::size_t best = 0;
            for (std::size_t turn = 1; turn < 4; ++turn) {
                best = apart(turn) < apart(best) - 1.0e-9 ? turn : best;
            }
            std::rotate(foot.begin(), foot.begin() + static_cast<std::ptrdiff_t>(best), foot.end());
            return foot;
        }
    }
    const auto border = SeenFrom(f, t.border);
    std::vector<Vec2> best;
    double most = 0.0;
    for (const double wide : {1.0, 1.5, 1.0 / 1.5, 2.0, 0.5}) {
        const auto corners = Rectangle(1.0, wide);
        double scale = 1.0e100;
        for (const auto& corner : corners) {
            const double distant = Reach(border, std::atan2(corner.v, corner.u));
            scale = std::min(scale, (distant > 0.0 ? distant : t.reach) / std::hypot(corner.u, corner.v));
        }
        if (scale * scale * wide > most * (1.0 + 1.0e-9)) {
            most = scale * scale * wide;
            best = Rectangle(scale, scale * wide);
        }
    }
    return best;
}

/// From 0 to 1, fast at first, like the flare of a trumpet.
double Ease(double t) {
    t = 1.0 - std::clamp(t, 0.0, 1.0);
    return 1.0 - t * t;
}

double VolumeOf(const TopoDS_Shape& shape) {
    GProp_GProps properties;
    BRepGProp::VolumeProperties(shape, properties);
    return properties.Mass();
}

/// A surface that the rows of points pull towards them, as a spline does. It stays within the points, so it
/// has no waves and no folds that they do not have. `around` closes it smoothly along each row.
occ::handle<Geom_BSplineSurface> SurfaceOf(const std::vector<std::vector<Vec3>>& rows, bool around) {
    const int across = static_cast<int>(rows.front().size()), along = static_cast<int>(rows.size());
    NCollection_Array2<gp_Pnt> poles(1, across, 1, along);
    for (int i = 0; i < across; ++i) {
        for (int j = 0; j < along; ++j) {
            poles.SetValue(i + 1, j + 1, ToPoint(rows[static_cast<std::size_t>(j)][static_cast<std::size_t>(i)]));
        }
    }
    const auto clamped = [](int count, int degree, NCollection_Array1<double>& knots, NCollection_Array1<int>& mults) {
        const int spans = count - degree;
        knots.Resize(1, spans + 1, false);
        mults.Resize(1, spans + 1, false);
        for (int i = 0; i <= spans; ++i) {
            knots.SetValue(i + 1, static_cast<double>(i));
            mults.SetValue(i + 1, i == 0 || i == spans ? degree + 1 : 1);
        }
    };
    NCollection_Array1<double> uKnots, vKnots;
    NCollection_Array1<int> uMults, vMults;
    const int vDegree = std::min(3, along - 1);
    clamped(along, vDegree, vKnots, vMults);
    if (!around) {
        clamped(across, 1, uKnots, uMults);
        return new Geom_BSplineSurface(poles, uKnots, vKnots, uMults, vMults, 1, vDegree);
    }
    uKnots.Resize(1, across + 1, false);
    uMults.Resize(1, across + 1, false);
    for (int i = 0; i <= across; ++i) {
        uKnots.SetValue(i + 1, static_cast<double>(i));
        uMults.SetValue(i + 1, 1);
    }
    return new Geom_BSplineSurface(poles, uKnots, vKnots, uMults, vMults, 3, vDegree, true, false);
}

} // namespace

double HeldLength(const Terminal& t, double lift) {
    // A round part hides the arm up to its surface.
    return 0.6 * t.depth + 0.03 * std::max(lift - t.depth, 0.0);
}

namespace {

/// Makes the stations along an arm
class StationMaking {
public:
    StationMaking(const Arm& arm, Section section, const std::vector<double>& places, double inset)
        : arm_(arm), section_(section), places_(places), inset_(inset) {}

    Stations Run();

private:
    bool IsFoot(double at);
    void PlaceFrames();
    std::vector<kernel::Vec2> Slim(double radius);
    void FindReaches();
    std::vector<kernel::Vec2> FootOf(const Terminal& t, const Frame& f);
    Stations Widen();

    const Arm& arm_;
    Section section_;
    const std::vector<double>& places_;
    double inset_;
    double total_ = 0.0;
    double heldStart_ = 0.0;
    double heldEnd_ = 0.0;
    Stations out_;
    Vec3 x_;
    double kSpare_ = 0.35;
    std::vector<double> scales_;
};

Stations StationMaking::Run() {
    total_ = arm_.course.Total();
    heldStart_ = arm_.start ? HeldLength(*arm_.start, arm_.startLift) : 0.0;
    heldEnd_ = arm_.end ? HeldLength(*arm_.end, arm_.endLift) : 0.0;
    x_ = arm_.start ? arm_.start->xDir : arm_.flat ? *arm_.flat
                                                   : AnyAcross(arm_.course.Direction(0.0));
    PlaceFrames();

    FindReaches();

    // An outline has to stay between its neighbours, or the arm would cross itself on the inside of a bend.
    // It gets smaller until it does. A foot cannot.
    scales_ = std::vector<double>(places_.size(), 1.0);
    return Widen();
}

bool StationMaking::IsFoot(double at) {
    return (arm_.start && at <= heldStart_ + 1.0e-9) || (arm_.end && at >= total_ - heldEnd_ - 1.0e-9);
}

void StationMaking::PlaceFrames() {
    for (const double at : places_) {
        Frame f;
        f.at = arm_.course.At(at);
        f.along = arm_.start && at <= heldStart_ + 1.0e-9        ? arm_.start->out
                  : arm_.end && at >= total_ - heldEnd_ - 1.0e-9 ? arm_.end->out * -1.0
                                                                 : arm_.course.Direction(at);
        if (arm_.flat) {
            x_ = *arm_.flat;
        }
        const Vec3 across = Across(x_, f.along);
        x_ = Length(across) > 1.0e-6 ? Unit(across) : AnyAcross(f.along);
        f.x = x_;
        f.y = Cross(f.along, f.x);
        out_.frames.push_back(f);
    }
    // An arm with flat sides turns evenly on its way, so that it arrives as the far foot lies.
    if (section_ != Section::Round && !arm_.flat && arm_.end && arm_.end->isRectangle) {
        const Frame& last = out_.frames.back();
        double turn = std::atan2(Dot(arm_.end->xDir, last.y), Dot(arm_.end->xDir, last.x));
        turn -= 0.5 * kPi * std::round(turn / (0.5 * kPi));
        for (std::size_t i = 0; i < places_.size(); ++i) {
            const double part = std::clamp(places_[i] / std::max(total_, 1.0e-12), 0.0, 1.0);
            const double angle = turn * (arm_.start && arm_.start->isRectangle ? part * part * (3.0 - 2.0 * part) : 1.0);
            Frame& f = out_.frames[i];
            f.x = f.x * std::cos(angle) + f.y * std::sin(angle);
            f.y = Cross(f.along, f.x);
        }
    }
}

std::vector<kernel::Vec2> StationMaking::Slim(double radius) {
    if (section_ == Section::Flat) { // Twice as wide as thick
        return Rectangle(0.62 * radius, 1.25 * radius);
    }
    if (section_ == Section::Square) {
        return Rectangle(0.7 * radius, 0.7 * radius);
    }
    std::vector<Vec2> ring;
    for (int k = 0; k < kRingPoints; ++k) {
        ring.push_back({radius * std::cos(2.0 * kPi * k / kRingPoints), radius * std::sin(2.0 * kPi * k / kRingPoints)});
    }
    return ring;
}

void StationMaking::FindReaches() {
    const auto first = arm_.start ? FootOf(*arm_.start, out_.frames.front()) : std::vector<Vec2>{};
    const auto last = arm_.end ? FootOf(*arm_.end, out_.frames.back()) : std::vector<Vec2>{};
    // It gets slim while it still runs straight, as a wide one could not follow a bend. The tighter the bend
    // that follows, the more of that is done before it.
    const auto flare = [&](const Terminal& t, double lift, double straight, double bend, double held, double most) {
        const double hidden = 0.6 * t.depth;
        const double usual = 1.2 * (lift - hidden);
        const double fast = 1.6 * (straight - hidden);
        const double length = fast + (usual - fast) * std::clamp((bend / std::max(t.reach, 1.0e-12) - 0.8) / 1.2, 0.0, 1.0);
        return std::max(std::min({usual, length, most * total_ - held}), 1.0e-9);
    };
    const double firstLength =
        arm_.start ? flare(*arm_.start, arm_.startLift, arm_.startStraight, arm_.startBend, heldStart_, arm_.end ? 0.48 : 0.8)
                   : 1.0;
    const double lastLength = arm_.end ? flare(*arm_.end, arm_.endLift, arm_.endStraight, arm_.endBend, heldEnd_, arm_.start ? 0.48 : 0.8) : 1.0;
    for (std::size_t i = 0; i < places_.size(); ++i) {
        const Frame& f = out_.frames[i];
        const double at = places_[i];
        const double radius = arm_.startRadius + (arm_.endRadius - arm_.startRadius) * std::clamp(at / std::max(total_, 1.0e-12), 0.0, 1.0);
        const bool nearEnd = arm_.end && (at > 0.5 * total_ || !arm_.start);
        const std::vector<Vec2>* foot = nearEnd ? &last : arm_.start ? &first
                                                                     : nullptr;
        const auto thin = Slim(radius);
        const double part = !foot ? 1.0 : Ease(nearEnd ? (total_ - at - heldEnd_) / lastLength : (at - heldStart_) / firstLength);
        std::vector<Vec3> points;
        for (std::size_t k = 0; k < thin.size(); ++k) {
            const Vec2 from = foot ? (*foot)[k] : thin[k];
            points.push_back(f.at + f.x * (from.u + (thin[k].u - from.u) * part) + f.y * (from.v + (thin[k].v - from.v) * part));
        }
        out_.rings.push_back(std::move(points));
    }
}

std::vector<kernel::Vec2> StationMaking::FootOf(const Terminal& t, const Frame& f) {
    if (section_ == Section::Round) {
        return RoundFoot(t, f);
    }
    auto foot = FlatFoot(t, f);
    for (auto& p : foot) {
        const double distant = std::max(std::hypot(p.u, p.v), 1.0e-12);
        const double part = std::max(0.3, 1.0 - inset_ * std::numbers::sqrt2 / distant);
        p = {p.u * part, p.v * part};
    }
    return foot;
}

Stations StationMaking::Widen() {
    for (std::size_t i = 0; i < places_.size(); ++i) {
        const Frame& f = out_.frames[i];
        double& scale = scales_[i];
        for (const auto& p : out_.rings[i]) {
            const Vec3 d = p - f.at;
            if (i + 1 < places_.size()) {
                const Frame& next = out_.frames[i + 1];
                const double room = Dot(next.at - f.at, next.along);
                const double reach = Dot(d, next.along);
                if (room > 0.0 && reach > 1.0e-12) {
                    scale = std::min(scale, (1.0 - kSpare_) * room / reach);
                }
            }
            if (i > 0) {
                const Frame& before = out_.frames[i - 1];
                const double room = Dot(f.at - before.at, before.along);
                const double reach = -Dot(d, before.along);
                if (room > 0.0 && reach > 1.0e-12) {
                    scale = std::min(scale, (1.0 - kSpare_) * room / reach);
                }
            }
        }
        if (IsFoot(places_[i])) {
            out_.fits = out_.fits && scale > 0.999;
            scale = 1.0;
        }
    }
    // A narrow place widens little by little, so that it does not look pinched.
    constexpr double kWiden = 1.12;
    for (std::size_t i = 1; i < places_.size(); ++i) {
        scales_[i] = IsFoot(places_[i]) ? 1.0 : std::min(scales_[i], scales_[i - 1] < 1.0 ? scales_[i - 1] * kWiden : 1.0);
    }
    for (std::size_t i = places_.size() - 1; i-- > 0;) {
        scales_[i] = IsFoot(places_[i]) ? 1.0 : std::min(scales_[i], scales_[i + 1] < 1.0 ? scales_[i + 1] * kWiden : 1.0);
    }
    for (std::size_t i = 0; i < places_.size(); ++i) {
        for (auto& p : out_.rings[i]) {
            p = out_.frames[i].at + (p - out_.frames[i].at) * scales_[i];
        }
    }
    return out_;
}

} // namespace

Stations StationsOf(const Arm& arm, Section section, const std::vector<double>& places, double inset) {
    return StationMaking(arm, section, places, inset).Run();
}

TopoDS_Shape SolidArm(const Arm& arm, Section section) {
    const double total = arm.course.Total();
    const double from = arm.start ? HeldLength(*arm.start, arm.startLift) : 0.0;
    const double to = total - (arm.end ? HeldLength(*arm.end, arm.endLift) : 0.0);
    const double widest = std::max({arm.startRadius, arm.endRadius, 1.0e-9});
    if (to - from < 0.05 * widest) {
        return {};
    }
    std::vector<double> places;
    if (arm.start) {
        places.push_back(0.0);
    }
    const int count = std::clamp(static_cast<int>(std::lround((to - from) / (0.8 * widest))), 8, 24);
    for (int i = 0; i <= count; ++i) {
        places.push_back(from + (to - from) * i / count);
    }
    if (arm.end) {
        places.push_back(total);
    }
    auto stations = StationsOf(arm, section, places);
    if (!stations.fits) {
        return {};
    }
    const auto sink = [&](std::size_t row, const Vec3& by) {
        stations.frames[row].at = stations.frames[row].at - by;
        for (auto& p : stations.rings[row]) {
            p = p - by;
        }
    };
    if (arm.start && arm.startSink > 0.0) {
        sink(0, arm.start->out * arm.startSink);
    }
    if (arm.end && arm.endSink > 0.0) {
        sink(places.size() - 1, arm.end->out * arm.endSink);
    }

    BRepBuilderAPI_Sewing sewing(1.0e-6);
    const auto& rings = stations.rings;
    const auto cap = [&](std::size_t row, const TopoDS_Wire& wire) {
        const Frame& f = stations.frames[row];
        sewing.Add(BRepBuilderAPI_MakeFace(gp_Pln(ToPoint(f.at), ToDirection(f.along)), wire, true).Face());
    };
    if (section == Section::Round) {
        const auto surface = SurfaceOf(rings, true);
        sewing.Add(BRepBuilderAPI_MakeFace(surface, 1.0e-7).Face());
        double v0 = 0.0, v1 = 0.0, u0 = 0.0, u1 = 0.0;
        surface->Bounds(u0, u1, v0, v1);
        cap(0, BRepBuilderAPI_MakeWire(BRepBuilderAPI_MakeEdge(surface->VIso(v0)).Edge()).Wire());
        cap(rings.size() - 1, BRepBuilderAPI_MakeWire(BRepBuilderAPI_MakeEdge(surface->VIso(v1)).Edge()).Wire());
    } else {
        for (std::size_t k = 0; k < 4; ++k) {
            std::vector<std::vector<Vec3>> rows;
            for (const auto& ring : rings) {
                rows.push_back({ring[k], ring[(k + 1) % 4]});
            }
            sewing.Add(BRepBuilderAPI_MakeFace(SurfaceOf(rows, false), 1.0e-7).Face());
        }
        for (const std::size_t row : {std::size_t{0}, rings.size() - 1}) {
            BRepBuilderAPI_MakePolygon ring;
            for (const auto& p : rings[row]) {
                ring.Add(ToPoint(p));
            }
            ring.Close();
            cap(row, ring.Wire());
        }
    }
    sewing.Perform();
    TopExp_Explorer shells(sewing.SewedShape(), TopAbs_SHELL);
    if (!shells.More()) {
        return {};
    }
    ShapeFix_Shell fix(TopoDS::Shell(shells.Current()));
    fix.Perform();
    BRepBuilderAPI_MakeSolid make(fix.Shell());
    if (!make.IsDone()) {
        return {};
    }
    TopoDS_Shape solid = make.Solid();
    if (VolumeOf(solid) < 0.0) {
        solid.Reverse();
    }
    return BRepCheck_Analyzer(solid).IsValid() ? solid : TopoDS_Shape();
}

} // namespace spark3d::connect
