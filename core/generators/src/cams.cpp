#include "spark3d/generators/cams.hpp"

#include "spark3d/generators/keyways.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/outline_solids.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>

namespace spark3d::generators {

namespace {

using kernel::KernelAdapter;
using kernel::ProfileCurve;
using kernel::Shape;
using kernel::SketchCurveKind;
using kernel::Vec2;
using kernel::Vec3;
using Made = kernel::Result<Shape>;

constexpr double kPi = std::numbers::pi;
constexpr double kDegree = kPi / 180.0;
constexpr double kSame = 1.0e-9;
constexpr double kEase = 0.1; // Share of the time in which a uniform motion starts, and stops again

/// The share of the way, from 0 to 1, at a share of the time.
double Share(CamMotion motion, double t) {
    switch (motion) {
    case CamMotion::Cycloidal: return t - std::sin(2.0 * kPi * t) / (2.0 * kPi);
    case CamMotion::Harmonic: return 0.5 * (1.0 - std::cos(kPi * t));
    case CamMotion::Polynomial: return t * t * t * (10.0 + t * (-15.0 + 6.0 * t));
    case CamMotion::Parabolic: return t < 0.5 ? 2.0 * t * t : 1.0 - 2.0 * (1.0 - t) * (1.0 - t);
    case CamMotion::Uniform: break;
    }
    if (t < kEase) {
        return t * t / (2.0 * kEase * (1.0 - kEase));
    }
    return t > 1.0 - kEase ? 1.0 - (1.0 - t) * (1.0 - t) / (2.0 * kEase * (1.0 - kEase)) : (t - 0.5 * kEase) / (1.0 - kEase);
}
double Speed(CamMotion motion, double t) {
    switch (motion) {
    case CamMotion::Cycloidal: return 1.0 - std::cos(2.0 * kPi * t);
    case CamMotion::Harmonic: return 0.5 * kPi * std::sin(kPi * t);
    case CamMotion::Polynomial: return 30.0 * t * t * (1.0 - t) * (1.0 - t);
    case CamMotion::Parabolic: return t < 0.5 ? 4.0 * t : 4.0 * (1.0 - t);
    case CamMotion::Uniform: break;
    }
    return std::min({t / kEase, 1.0, (1.0 - t) / kEase}) / (1.0 - kEase);
}

struct State {
    double lift = 0.0;
    double speed = 0.0; // mm per radian
};
/// Which part of the cycle an angle at a border belongs to is up to `early`.
State At(const CamSpec& s, double degrees, bool early = false) {
    double a = std::fmod(std::fmod(degrees, 360.0) + 360.0, 360.0);
    if (early && a < kSame) {
        a = 360.0;
    }
    const auto within = [&](double end) { return early ? a <= end + kSame : a < end - kSame; };
    if (within(s.rise)) {
        const double t = a / s.rise;
        return {s.lift * Share(s.motion, t), s.lift * Speed(s.motion, t) / (s.rise * kDegree)};
    }
    if (within(s.rise + s.hold)) {
        return {s.lift, 0.0};
    }
    if (within(s.rise + s.hold + s.fall)) {
        const double t = (a - s.rise - s.hold) / s.fall;
        return {s.lift * (1.0 - Share(s.motion, t)), -s.lift * Speed(s.motion, t) / (s.fall * kDegree)};
    }
    return {};
}

std::string Problem(const CamSpec& s) {
    if (s.base <= 0.0 || s.lift <= 0.0 || s.width <= 0.0 || s.roller <= 0.0) {
        return "A cam needs a base, a lift, a roller and a width";
    }
    if (s.rise < 5.0 || s.fall < 5.0 || s.hold < 0.0 || s.rise + s.hold + s.fall > 360.0 + 1.0e-6) {
        return "Rise and fall need 5 degrees or more each, and with the rest at the top not more than 360";
    }
    if (s.kind == CamKind::Disc && std::abs(s.offset) >= s.base) {
        return "The follower must stand within the base circle";
    }
    if (s.kind == CamKind::Linear && s.length <= 0.0) {
        return "The plate needs a length";
    }
    if (s.kind == CamKind::Cylinder) {
        if (s.width <= s.lift + 2.0 * s.roller + 1.0) {
            return "The drum is too short for the lift and the roller";
        }
        if (s.depth <= 0.0 || s.depth >= s.base - 1.0) {
            return "The groove is too deep for the drum";
        }
    }
    return {};
}

double StartHeight(const CamSpec& s) { return std::sqrt((s.base + s.roller) * (s.base + s.roller) - s.offset * s.offset); }

/// The middle of the roller and the way it goes, as seen from the cam. For a drum, on its unrolled surface.
struct Track {
    Vec2 at{};
    Vec2 along{}; // Per radian
};
Track TrackAt(const CamSpec& s, double degrees, bool early = false) {
    const auto state = At(s, degrees, early);
    const double angle = degrees * kDegree;
    if (s.kind == CamKind::Disc) {
        const double y = StartHeight(s) + state.lift;
        const Vec2 out{std::cos(angle), std::sin(angle)};
        const Vec2 side{-out.v, out.u};
        // The point y * out + offset * side, and its change with the angle
        return {{y * out.u + s.offset * side.u, y * out.v + s.offset * side.v},
                {state.speed * out.u + y * side.u - s.offset * out.u, state.speed * out.v + y * side.v - s.offset * out.v}};
    }
    if (s.kind == CamKind::Linear) {
        const double step = s.length / (2.0 * kPi);
        return {{angle * step, s.base + s.roller + state.lift}, {step, state.speed}};
    }
    return {{angle * s.base, 0.5 * (s.width - s.lift) + state.lift}, {s.base, state.speed}};
}

/// Beside the way of the roller, at this distance to its left.
Vec2 Beside(const Track& t, double left) {
    const double size = std::hypot(t.along.u, t.along.v);
    return {t.at.u - left * t.along.v / size, t.at.v + left * t.along.u / size};
}

std::vector<double> Borders(const CamSpec& s) { return {0.0, s.rise, s.rise + s.hold, s.rise + s.hold + s.fall, 360.0}; }

int StepsFor(double degrees) { return std::max(8, static_cast<int>(std::ceil(degrees / 3.0))); }

} // namespace

double CamLift(const CamSpec& spec, double degrees) { return At(spec, degrees).lift; }

kernel::Result<CamFacts> DescribeCam(const CamSpec& spec) {
    using Out = kernel::Result<CamFacts>;
    if (auto problem = Problem(spec); !problem.empty()) {
        return Out::Failure(std::move(problem));
    }
    CamFacts facts;
    const auto borders = Borders(spec);
    for (std::size_t part = 0; part + 1 < borders.size(); ++part) {
        const double from = borders[part];
        const double to = borders[part + 1];
        const int steps = 720;
        for (int i = 0; to > from + kSame && i <= steps; ++i) {
            const double at = from + (to - from) * i / steps;
            const auto track = TrackAt(spec, at, i == steps);
            const double way = std::atan2(track.along.v, track.along.u);
            // How far the push on the follower leans away from the way that it moves
            const double free = spec.kind == CamKind::Disc ? at * kDegree + 0.5 * kPi : 0.0;
            const double lean = std::abs(std::remainder(way - free, 2.0 * kPi));
            facts.largestPressureAngle = std::max(facts.largestPressureAngle, lean / kDegree);
            if (i == 0 || i == steps) {
                continue;
            }
            const double h = std::min(0.02, 0.4 * (to - from) / steps);
            const auto a = TrackAt(spec, at - h);
            const auto b = TrackAt(spec, at + h);
            const double turn = std::remainder(std::atan2(b.along.v, b.along.u) - std::atan2(a.along.v, a.along.u), 2.0 * kPi);
            const double bend = turn / (2.0 * h * kDegree) / std::hypot(track.along.u, track.along.v); // Positive to the left
            // Solid lies on the left of a disc and below a plate. A groove has a wall on both sides.
            const double outwards = spec.kind == CamKind::Disc ? bend : spec.kind == CamKind::Linear ? -bend : std::abs(bend);
            if (outwards > 1.0e-6 && (facts.smallestCurve == 0.0 || 1.0 / outwards < facts.smallestCurve)) {
                facts.smallestCurve = 1.0 / outwards;
            }
        }
    }
    facts.undercut = facts.smallestCurve > 0.0 && facts.smallestCurve < spec.roller;
    return Out::Success(facts);
}

kernel::Result<Shape> MakeCam(const CamSpec& spec, const GearBody& body) {
    const auto facts = DescribeCam(spec);
    if (!facts) {
        return Made::Failure(facts.error);
    }
    if (facts.value.undercut) {
        return Made::Failure("The roller is too large for the bends of this cam. Take a smaller roller, a larger base or more degrees for the way");
    }
    Made cam = Made::Failure({});
    if (spec.kind == CamKind::Cylinder) {
        const auto drum = KernelAdapter::MakeCylinder(spec.base, spec.width, {{0, 0, 0}, {0, 0, 1}});
        std::vector<std::vector<Vec3>> loops(4);
        const int count = 360 / 3;
        const double outside = spec.base + 1.0;
        for (int i = 0; i < count; ++i) {
            const auto track = TrackAt(spec, i * 3.0);
            const Vec2 low = Beside(track, -spec.roller);
            const Vec2 high = Beside(track, spec.roller);
            const auto on = [&](const Vec2& p, double radius) { return Vec3{radius * std::cos(p.u / spec.base), radius * std::sin(p.u / spec.base), p.v}; };
            loops[0].push_back(on(low, spec.base - spec.depth));
            loops[1].push_back(on(low, outside));
            loops[2].push_back(on(high, outside));
            loops[3].push_back(on(high, spec.base - spec.depth));
        }
        const auto groove = kernel::MakeClosedBand(loops);
        cam = drum && groove ? KernelAdapter::Boolean(drum.value, groove.value, kernel::BooleanOp::Cut) : (drum ? groove : drum);
    } else {
        std::vector<ProfileCurve> outline;
        const double solid = spec.kind == CamKind::Disc ? spec.roller : -spec.roller;
        const auto borders = Borders(spec);
        for (std::size_t part = 0; part + 1 < borders.size(); ++part) {
            const double from = borders[part];
            const double to = borders[part + 1];
            if (to - from < 1.0e-6) {
                continue;
            }
            const bool rests = part % 2 == 1;
            const int steps = rests ? 1 : StepsFor(to - from);
            ProfileCurve curve{rests && spec.kind == CamKind::Linear ? SketchCurveKind::Line : SketchCurveKind::Spline, {}, 0.0};
            for (int i = 0; i <= steps; ++i) {
                curve.points.push_back(Beside(TrackAt(spec, from + (to - from) * i / steps, i == steps), solid));
            }
            if (rests && spec.kind == CamKind::Disc) {
                curve.kind = SketchCurveKind::Arc;
                curve.points.insert(curve.points.begin(), Vec2{0.0, 0.0});
            }
            if (!outline.empty()) {
                // A motion with a shock leaves a corner, where the walls beside the roller do not meet.
                const Vec2 end = outline.back().points.back();
                const Vec2 start = curve.points[curve.kind == SketchCurveKind::Arc ? 1 : 0];
                if (std::hypot(end.u - start.u, end.v - start.v) > 1.0e-6) {
                    outline.push_back({SketchCurveKind::Line, {end, start}, 0.0});
                }
            }
            outline.push_back(std::move(curve));
        }
        if (spec.kind == CamKind::Linear) {
            const Vec2 first = outline.front().points.front();
            const Vec2 last = outline.back().points.back();
            outline.push_back({SketchCurveKind::Line, {last, {last.u, 0.0}}, 0.0});
            outline.push_back({SketchCurveKind::Line, {{last.u, 0.0}, {first.u, 0.0}}, 0.0});
            outline.push_back({SketchCurveKind::Line, {{first.u, 0.0}, first}, 0.0});
        } else {
            const Vec2 first = outline.front().points[outline.front().kind == SketchCurveKind::Arc ? 1 : 0];
            const Vec2 last = outline.back().points.back();
            if (std::hypot(last.u - first.u, last.v - first.v) > 1.0e-6) {
                outline.push_back({SketchCurveKind::Line, {last, first}, 0.0});
            }
        }
        cam = kernel::ExtrudeOutline(outline, spec.width);
    }
    if (!cam || spec.kind == CamKind::Linear) {
        return cam;
    }
    double top = spec.width;
    if (body.hubDiameter > 0.0 && body.hubLength > 0.0) {
        top += body.hubLength;
        const auto hub = KernelAdapter::MakeCylinder(0.5 * body.hubDiameter, top, {{0, 0, 0}, {0, 0, 1}});
        cam = hub ? kernel::UniteSolids({cam.value, hub.value}) : hub;
    }
    const double room = spec.kind == CamKind::Cylinder ? spec.base - spec.depth : spec.base;
    if (body.bore < 0.0 || 0.5 * body.bore >= room) {
        return Made::Failure("The bore is too wide for the cam");
    }
    if (cam && body.bore > 0.0) {
        const auto drill = KernelAdapter::MakeCylinder(0.5 * body.bore, top + 2.0, {{0, 0, -1}, {0, 0, 1}});
        cam = drill ? KernelAdapter::Boolean(cam.value, drill.value, kernel::BooleanOp::Cut) : drill;
        if (cam && body.keyway) {
            cam = CutHubKeyway(cam.value, body.bore, -1.0, top + 1.0);
        }
    }
    return cam;
}

} // namespace spark3d::generators
