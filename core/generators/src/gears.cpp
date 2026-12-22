#include "spark3d/generators/gears.hpp"

#include "spark3d/generators/keyways.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/outline_solids.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <string>
#include <utility>

namespace spark3d::generators {

namespace {

using kernel::BooleanOp;
using kernel::KernelAdapter;
using kernel::ProfileCurve;
using kernel::SketchCurveKind;
using kernel::Vec2;
using kernel::Vec3;
using Made = Result<Shape>;
using Outline = std::vector<ProfileCurve>;

constexpr double kPi = std::numbers::pi;
constexpr double kDegree = kPi / 180.0;
constexpr double kToolRounding = 0.38; // Tip radius of the rack cutter, as a share of the module (ISO 53)
constexpr double kWormDedendum = 1.2;
constexpr double kDefaultRim = 3.0; // Modules

const kernel::Axis3 kZ{};

double Involute(double angle) {
    return std::tan(angle) - angle;
}

/// The angle whose involute function is `value`.
double InvoluteAngle(double value) {
    double low = 0.0;
    double high = 1.5;
    for (int i = 0; i < 80; ++i) {
        const double middle = 0.5 * (low + high);
        (Involute(middle) < value ? low : high) = middle;
    }
    return 0.5 * (low + high);
}

/// A point of a tooth flank: its distance from the axis and its angle from the middle of the gap.
struct FlankPoint {
    double radius = 0.0;
    double angle = 0.0;
};

struct Flank {
    double rootAngle = 0.0;           // Where the flat bottom of the gap ends
    std::vector<FlankPoint> fillet;   // From the root outwards
    std::vector<FlankPoint> involute; // Goes on from there to the tip
    double tipRadius = 0.0;
    double rootRadius = 0.0;
    bool undercut = false;
};

/// The shape that a rack cutter gives to a gear of any size, also one with a fraction of teeth.
/// All lengths are in mm, in the plane of the gear.
struct Cut {
    double pitchRadius = 0.0;
    double teeth = 0.0;
    double pressureAngle = 0.0;  // In the plane of the gear, in radians
    double halfGap = 0.0;        // Of the cutter's tooth at its middle line
    double shift = 0.0;
    double addendum = 0.0;
    double dedendum = 0.0;
    double rounding = 0.0;
};

Result<Flank> CutFlank(const Cut& cut) {
    using Out = Result<Flank>;
    const double r = cut.pitchRadius;
    const double alpha = cut.pressureAngle;
    const double sine = std::sin(alpha);
    const double cosine = std::cos(alpha);
    const double base = r * cosine;
    Flank flank;
    flank.tipRadius = r + cut.addendum + cut.shift;
    flank.rootRadius = r - cut.dedendum + cut.shift;
    if (flank.rootRadius <= 0.05 * r) {
        return Out::Failure("The teeth are too deep for the size of the gear");
    }

    // A rounding that would make the tip of the cutter wider than it is gets smaller.
    const double widest = (cut.halfGap - cut.dedendum * std::tan(alpha)) / (1.0 / cosine - std::tan(alpha));
    if (widest <= 0.0) {
        return Out::Failure("The pressure angle is too large for the depth of the teeth");
    }
    const double rounding = std::min(cut.rounding, 0.95 * widest);
    const double centerAcross =
        cut.halfGap - (cut.dedendum - rounding) * std::tan(alpha) - rounding / cosine;
    const double centerDepth = cut.dedendum - rounding - cut.shift; // Below the line that rolls on the gear
    if (centerDepth <= 0.0) {
        return Out::Failure("The profile shift is too large");
    }

    const double gapAtPitch = (cut.halfGap - cut.shift * std::tan(alpha)) / r;
    const auto involuteAngle = [&](double radius) {
        return gapAtPitch + Involute(std::acos(std::min(1.0, base / radius))) - Involute(alpha);
    };
    // The rounded tip of the cutter leaves the fillet while it rolls `across` past the middle.
    const auto filletPoint = [&](double across) -> FlankPoint {
        const double stretch = 1.0 + rounding / std::hypot(across, centerDepth);
        const double x = across * stretch;
        const double y = r - centerDepth * stretch;
        const double turned = (across - centerAcross) / r;
        return {std::hypot(x, y), std::atan2(x, y) - turned};
    };

    double last = centerDepth / std::tan(alpha);
    flank.undercut = centerDepth / sine + rounding > r * sine;
    if (flank.undercut) {
        // The fillet cuts into the involute. The tooth goes on where the two cross.
        constexpr int kSteps = 4000;
        bool found = false;
        for (int i = 1; i <= kSteps && !found; ++i) {
            const double across = last * i / kSteps;
            const FlankPoint p = filletPoint(across);
            if (p.radius > base && involuteAngle(p.radius) >= p.angle) {
                last = across;
                found = true;
            }
        }
        if (!found) {
            return Out::Failure("The gear has too few teeth. Use more teeth or a positive profile shift");
        }
    }
    flank.rootAngle = centerAcross / r;
    constexpr int kFilletPoints = 7;
    for (int i = 0; i <= kFilletPoints; ++i) {
        const double part = static_cast<double>(i) / kFilletPoints;
        // The cutter leaves the root line slowly at first, so the points lie closer there.
        flank.fillet.push_back(filletPoint(last * part * part));
    }
    const double start = flank.fillet.back().radius;
    if (start >= flank.tipRadius) {
        return Out::Failure("The gear has too few teeth. Use more teeth or a positive profile shift");
    }
    flank.involute.push_back(flank.fillet.back());
    constexpr int kInvolutePoints = 8;
    const double from = std::sqrt(std::max(0.0, start * start - base * base));
    const double to = std::sqrt(flank.tipRadius * flank.tipRadius - base * base);
    for (int i = 1; i <= kInvolutePoints; ++i) {
        const double radius = std::hypot(base, from + (to - from) * i / kInvolutePoints);
        flank.involute.push_back({radius, involuteAngle(radius)});
    }
    const double tipHalf = kPi / cut.teeth - flank.involute.back().angle;
    if (tipHalf * flank.tipRadius < 0.02 * cut.halfGap) {
        return Out::Failure("The teeth would end in a point. Use more teeth or a smaller profile shift");
    }
    return Out::Success(std::move(flank));
}

Vec2 At(double radius, double angle) {
    return {radius * std::cos(angle), radius * std::sin(angle)};
}

void AddArc(Outline& outline, double radius, double from, double to) {
    outline.push_back({SketchCurveKind::Arc, {{0.0, 0.0}, At(radius, from), At(radius, to)}, 0.0});
}

/// Puts the same gap around the axis `count` times.
Outline Around(const Flank& flank, int count) {
    Outline outline;
    const double step = 2.0 * kPi / count;
    const auto side = [&](const std::vector<FlankPoint>& points, double middle, bool outwards) {
        ProfileCurve curve{SketchCurveKind::Spline, {}, 0.0};
        for (const auto& p : points) {
            curve.points.push_back(At(p.radius, outwards ? middle + p.angle : middle - p.angle));
        }
        if (!outwards) {
            std::reverse(curve.points.begin(), curve.points.end());
        }
        outline.push_back(std::move(curve));
    };
    const double tip = flank.involute.back().angle;
    for (int i = 0; i < count; ++i) {
        const double middle = i * step;
        if (flank.rootAngle * flank.rootRadius > 1.0e-5) {
            AddArc(outline, flank.rootRadius, middle - flank.rootAngle, middle + flank.rootAngle);
        }
        if (!flank.fillet.empty()) {
            side(flank.fillet, middle, true);
        }
        side(flank.involute, middle, true);
        AddArc(outline, flank.tipRadius, middle + tip, middle + step - tip);
        side(flank.involute, middle + step, false);
        if (!flank.fillet.empty()) {
            side(flank.fillet, middle + step, false);
        }
    }
    return outline;
}

double TransverseAngle(double normalAngleDeg, double helixDeg) {
    return std::atan(std::tan(normalAngleDeg * kDegree) / std::cos(helixDeg * kDegree));
}

Cut CutOf(const ToothSpec& t) {
    const double transverse = t.module / std::cos(t.helixAngle * kDegree);
    Cut cut;
    cut.pitchRadius = 0.5 * transverse * t.teeth;
    cut.teeth = t.teeth;
    cut.pressureAngle = TransverseAngle(t.pressureAngle, t.helixAngle);
    cut.halfGap = 0.25 * kPi * transverse + 0.5 * t.thinner;
    cut.shift = t.shift * t.module;
    cut.addendum = t.addendum * t.module;
    cut.dedendum = t.dedendum * t.module;
    cut.rounding = kToolRounding * t.module;
    return cut;
}

/// Everything that both gears of a pair need.
struct Pair {
    ToothSpec first;
    ToothSpec mating; // For a ring gear, the shape of its hole
    GearFacts facts;
    double pitchCone = 0.0;       // Bevel, in radians
    double matingPitchCone = 0.0;
    double workingAngle = 0.0;
    double wormLength = 0.0;
    double lead = 0.0;
};

std::string CheckSizes(const GearSpec& s) {
    const bool isWorm = s.kind == GearKind::Worm;
    if (s.kind < GearKind::Cylindrical || s.kind > GearKind::Worm) {
        return "Unknown kind of gear";
    }
    if (s.module < 0.05 || s.module > 100.0) {
        return "The module must be between 0.05 and 100 mm";
    }
    if (s.width <= 0.0) {
        return "The width must be positive";
    }
    if (isWorm ? s.teeth < 1 || s.teeth > 8 : s.teeth < 5 || s.teeth > 400) {
        return isWorm ? "A worm has from 1 to 8 threads" : "A gear needs from 5 to 400 teeth";
    }
    const int fewest = s.kind == GearKind::Rack ? 1 : 5;
    if (s.matingTeeth < fewest || s.matingTeeth > 400) {
        return "The second gear needs from " + std::to_string(fewest) + " to 400 teeth";
    }
    if (s.pressureAngle < 10.0 || s.pressureAngle > 30.0) {
        return "The pressure angle must be between 10 and 30 degrees";
    }
    if (std::abs(s.helixAngle) > 45.0) {
        return "The helix angle can be at most 45 degrees";
    }
    if (s.backlash < 0.0 || s.backlash > 0.5 * s.module) {
        return "The backlash must be between 0 and half the module";
    }
    return {};
}

Result<Pair> Plan(const GearSpec& s) {
    using Out = Result<Pair>;
    if (auto error = CheckSizes(s); !error.empty()) {
        return Out::Failure(std::move(error));
    }
    Pair pair;
    GearFacts& facts = pair.facts;
    const double m = s.module;
    const bool turned = s.kind == GearKind::Cylindrical || s.kind == GearKind::Internal || s.kind == GearKind::Rack;
    const double helix = turned ? s.helixAngle : 0.0;
    pair.first = {m, s.teeth, s.pressureAngle, helix, s.shift, 0.5 * s.backlash, 1.0, 1.25};
    pair.mating = {m, s.matingTeeth, s.pressureAngle, -helix, s.matingShift, 0.5 * s.backlash, 1.0, 1.25};
    facts.ratio = static_cast<double>(s.matingTeeth) / s.teeth;
    const double transverse = m / std::cos(helix * kDegree);
    const double alpha = TransverseAngle(s.pressureAngle, helix);
    const double r1 = 0.5 * transverse * s.teeth;
    const double r2 = 0.5 * transverse * s.matingTeeth;
    pair.workingAngle = alpha;

    if (s.kind == GearKind::Worm) {
        const double pitch = s.wormDiameter > 0.0 ? s.wormDiameter : 10.0 * m;
        if (pitch < 4.0 * m) {
            return Out::Failure("The pitch diameter of the worm must be at least 4 modules");
        }
        pair.lead = kPi * m * s.teeth;
        const double leadAngle = std::atan2(pair.lead, kPi * pitch) / kDegree;
        if (leadAngle > 45.0) {
            return Out::Failure("The worm has too many threads for its diameter");
        }
        const double across = std::cos(leadAngle * kDegree);
        // The wheel has the pitch and the depth of the worm along its axis.
        pair.mating.module = m * across;
        pair.mating.pressureAngle = std::atan(std::tan(s.pressureAngle * kDegree) * across) / kDegree;
        pair.mating.helixAngle = s.helixAngle < 0.0 ? -leadAngle : leadAngle;
        pair.mating.addendum = 1.0 / across;
        pair.mating.dedendum = 1.25 / across;
        facts.pitchDiameter = pitch;
        facts.tipDiameter = pitch + 2.0 * m;
        facts.rootDiameter = pitch - 2.0 * kWormDedendum * m;
        facts.matingPitchDiameter = m * s.matingTeeth;
        facts.matingTipDiameter = facts.matingPitchDiameter + 2.0 * m * (1.0 + s.matingShift * across);
        facts.matingRootDiameter = facts.matingPitchDiameter - 2.0 * m * (1.25 - s.matingShift * across);
        facts.centerDistance = 0.5 * (pitch + facts.matingPitchDiameter) + s.matingShift * pair.mating.module;
        pair.wormLength = s.wormLength > 0.0
                              ? s.wormLength
                              : 2.0 * std::sqrt(facts.matingTipDiameter * m) + 2.0 * m; // Covers all of the contact
    } else if (s.kind == GearKind::Bevel) {
        const double sigma = s.shaftAngle * kDegree;
        if (s.shaftAngle < 20.0 || s.shaftAngle > 150.0) {
            return Out::Failure("The angle between the shafts must be from 20 to 150 degrees");
        }
        pair.pitchCone = std::atan2(std::sin(sigma), facts.ratio + std::cos(sigma));
        pair.matingPitchCone = sigma - pair.pitchCone;
        if (pair.pitchCone > 85.0 * kDegree || pair.matingPitchCone > 85.0 * kDegree) {
            return Out::Failure("At this angle between the shafts one of the gears would be flat. Use a smaller angle");
        }
        if (std::abs(s.shift + s.matingShift) > 1.0e-9) {
            return Out::Failure("The profile shifts of two bevel gears must add up to 0");
        }
        const double cone = r1 / std::sin(pair.pitchCone);
        if (s.width > 0.45 * cone) {
            return Out::Failure("The teeth are too long for this size. Use a width of at most " +
                                std::to_string(static_cast<int>(0.45 * cone)) + " mm");
        }
        const auto sizes = [&](double r, double delta, double shift, double& pitch, double& tip, double& root) {
            pitch = 2.0 * r;
            tip = 2.0 * (r + (1.0 + shift) * m * std::cos(delta));
            root = 2.0 * (r - (1.25 - shift) * m * std::cos(delta));
        };
        sizes(r1, pair.pitchCone, s.shift, facts.pitchDiameter, facts.tipDiameter, facts.rootDiameter);
        sizes(r2, pair.matingPitchCone, s.matingShift, facts.matingPitchDiameter, facts.matingTipDiameter,
              facts.matingRootDiameter);
        facts.centerDistance = cone;
    } else {
        const double base1 = r1 * std::cos(alpha);
        const double base2 = r2 * std::cos(alpha);
        const double tangent = std::tan(s.pressureAngle * kDegree);
        const double pitch = 2.0 * kPi * base1 / s.teeth;
        const auto reach = [](double tip, double base) { return std::sqrt(std::max(0.0, tip * tip - base * base)); };
        facts.pitchDiameter = 2.0 * r1;
        facts.matingPitchDiameter = 2.0 * r2;
        if (s.kind == GearKind::Rack) {
            facts.matingPitchDiameter = 0.0;
            facts.centerDistance = r1 + s.shift * m;
            facts.ratio = 0.0;
            const double tip = r1 + (1.0 + s.shift) * m;
            facts.tipDiameter = 2.0 * tip;
            facts.rootDiameter = 2.0 * (r1 - (1.25 - s.shift) * m);
            facts.contactRatio = (reach(tip, base1) - r1 * std::sin(alpha) + (1.0 - s.shift) * m / std::sin(alpha)) / pitch;
        } else {
            const bool inside = s.kind == GearKind::Internal;
            if (inside && s.matingTeeth - s.teeth < 8) {
                return Out::Failure("The ring gear needs at least 8 teeth more than the gear inside it");
            }
            const double teeth = inside ? s.matingTeeth - s.teeth : s.matingTeeth + s.teeth;
            const double shifts = inside ? s.matingShift - s.shift : s.matingShift + s.shift;
            const double wanted = Involute(alpha) + 2.0 * shifts / teeth * tangent;
            if (wanted <= 0.0) {
                return Out::Failure("The profile shifts are too negative for these gears");
            }
            pair.workingAngle = InvoluteAngle(wanted);
            const double plain = 0.5 * transverse * teeth;
            facts.centerDistance = plain * std::cos(alpha) / std::cos(pair.workingAngle);
            if (!inside) {
                // Shorter teeth keep the clearance when the shifted gears move closer together.
                const double shorter = std::max(0.0, shifts - (facts.centerDistance - plain) / m);
                pair.first.addendum -= shorter;
                pair.mating.addendum -= shorter;
            } else {
                pair.mating.helixAngle = helix;
                pair.mating.thinner = -0.5 * s.backlash;
                pair.mating.addendum = 1.25;
                // Below its base circle a ring gear has no involute to run on.
                pair.mating.dedendum = std::min(1.0, (r2 - base2) / m + s.matingShift - 0.02);
                if (pair.mating.dedendum < 0.5) {
                    return Out::Failure("The ring gear has too few teeth");
                }
            }
            const double tip1 = r1 + (pair.first.addendum + s.shift) * m;
            facts.tipDiameter = 2.0 * tip1;
            facts.rootDiameter = 2.0 * (r1 - (1.25 - s.shift) * m);
            const double outer = r2 + (pair.mating.addendum + s.matingShift) * m;
            const double inner = r2 - (pair.mating.dedendum - s.matingShift) * m;
            facts.matingTipDiameter = 2.0 * (inside ? inner : outer);
            facts.matingRootDiameter = 2.0 * (inside ? outer : inner);
            const double along = facts.centerDistance * std::sin(pair.workingAngle);
            facts.contactRatio = inside ? (reach(tip1, base1) - reach(inner, base2) + along) / pitch
                                        : (reach(tip1, base1) + reach(outer, base2) - along) / pitch;
        }
        facts.contactRatio += s.width * std::sin(std::abs(helix) * kDegree) / (kPi * m);
    }

    // Making the flanks finds teeth that do not work, and those with weak roots.
    const auto examine = [](const Cut& cut, bool& undercut) -> std::string {
        const auto flank = CutFlank(cut);
        undercut = flank && flank.value.undercut;
        return flank ? std::string() : flank.error;
    };
    if (s.kind == GearKind::Bevel) {
        for (const bool mating : {false, true}) {
            Cut cut = CutOf(mating ? pair.mating : pair.first);
            const double flatten = std::cos(mating ? pair.matingPitchCone : pair.pitchCone);
            cut.pitchRadius /= flatten;
            cut.teeth /= flatten;
            if (auto error = examine(cut, mating ? facts.matingUndercut : facts.undercut); !error.empty()) {
                return Out::Failure(std::move(error));
            }
        }
        return Out::Success(std::move(pair));
    }
    if (s.kind != GearKind::Worm) {
        if (auto error = examine(CutOf(pair.first), facts.undercut); !error.empty()) {
            return Out::Failure(std::move(error));
        }
    }
    if (s.kind != GearKind::Rack) {
        if (auto error = examine(CutOf(pair.mating), facts.matingUndercut); !error.empty()) {
            return Out::Failure((s.kind == GearKind::Internal ? "Ring gear: " : "Second gear: ") + error);
        }
    }
    return Out::Success(std::move(pair));
}

/// Adds the hub, the bore and the keyway to a gear between `bottom` and `top`.
Made Finish(Made gear, const GearBody& body, double rootDiameter, double bottom, double top) {
    if (!gear) {
        return gear;
    }
    const bool hasHub = body.hubLength > 0.0 && body.hubDiameter > 0.0;
    if (body.bore < 0.0 || body.bore >= (hasHub ? std::min(rootDiameter, body.hubDiameter) : rootDiameter)) {
        return Made::Failure("The bore does not fit into the gear");
    }
    double end = top;
    if (hasHub) {
        if (body.hubDiameter >= rootDiameter) {
            return Made::Failure("The hub must be smaller than the root diameter of the teeth, which is " +
                                 std::to_string(rootDiameter).substr(0, 6) + " mm");
        }
        end = top + body.hubLength;
        const double middle = 0.5 * (bottom + top); // Starts inside, so that the two do not only touch
        const auto hub = KernelAdapter::MakeCylinder(0.5 * body.hubDiameter, end - middle, {{0.0, 0.0, middle}, {0.0, 0.0, 1.0}});
        gear = hub ? KernelAdapter::Boolean(gear.value, hub.value, BooleanOp::Fuse) : hub;
        if (!gear) {
            return gear;
        }
    }
    if (body.bore <= 0.0) {
        return gear;
    }
    const auto drill = KernelAdapter::MakeCylinder(0.5 * body.bore, end - bottom + 2.0, {{0.0, 0.0, bottom - 1.0}, {0.0, 0.0, 1.0}});
    gear = drill ? KernelAdapter::Boolean(gear.value, drill.value, BooleanOp::Cut) : drill;
    if (!gear || !body.keyway) {
        return gear;
    }
    const auto key = KeyForShaft(body.bore);
    if (key && body.bore + 2.0 * key->hubDepth >= (hasHub ? std::min(rootDiameter, body.hubDiameter) : rootDiameter)) {
        return Made::Failure("The keyway would cut through the gear. Use a smaller bore");
    }
    return CutHubKeyway(gear.value, body.bore, bottom - 1.0, end + 1.0);
}

double TurnOver(const ToothSpec& t, double width) {
    const double radius = 0.5 * t.module / std::cos(t.helixAngle * kDegree) * t.teeth;
    return width * std::tan(t.helixAngle * kDegree) / radius / kDegree;
}

Made MakeTeeth(const ToothSpec& t, double width) {
    const auto outline = ToothOutline(t);
    return outline ? kernel::ExtrudeOutline(outline.value, width, TurnOver(t, width)) : Made::Failure(outline.error);
}

Made Turned(const Made& shape, double degrees) {
    return shape ? kernel::RotateShape(shape.value, kZ, degrees) : shape;
}
Made Moved(const Made& shape, const Vec3& by) {
    return shape ? kernel::TranslateShape(shape.value, by) : shape;
}

/// The large end of a bevel gear lies on a cone. This says where a radius of that cone, rolled out
/// flat, lies in space: its distance from the axis, and its height above the point of the pitch cone.
Vec2 BevelPlace(const GearSpec& s, const ToothSpec& t, double delta, double flatRadius) {
    const double r = 0.5 * s.module * t.teeth;
    const double backTip = r / std::tan(delta) + r * std::tan(delta);
    return {flatRadius * std::cos(delta), backTip - flatRadius * std::sin(delta)};
}
/// The flat radius at which the cone passes into the flat back of the gear.
double BevelBack(const GearSpec& s, const ToothSpec& t, double delta) {
    const double root = 0.5 * s.module * t.teeth / std::cos(delta) - (t.dedendum - t.shift) * s.module;
    return root - (s.rim > 0.0 ? s.rim : 1.5 * s.module);
}

/// A bevel gear on the Z axis with the point of its pitch cone at the origin and its large end up.
Made MakeBevel(const GearSpec& s, const ToothSpec& t, double delta, const GearBody& body) {
    const double m = s.module;
    const double r = 0.5 * m * t.teeth;
    const double cone = r / std::sin(delta);
    const double flatRadius = r / std::cos(delta); // Of the back cone when it is rolled out
    Cut cut = CutOf(t);
    cut.pitchRadius = flatRadius;
    cut.teeth = t.teeth / std::cos(delta);
    auto flank = CutFlank(cut);
    if (!flank) {
        return Made::Failure(flank.error);
    }
    const auto place = [&](double radius) { return BevelPlace(s, t, delta, radius); };
    // Seen from the origin, every point of the large end is projected onto one plane.
    const double plane = r / std::tan(delta);
    const auto project = [&](double radius) {
        const Vec2 p = place(radius);
        return p.u * plane / p.v;
    };
    Flank& f = flank.value;
    const Vec2 tip = place(f.tipRadius);
    const Vec2 inner = place(BevelBack(s, t, delta));
    for (auto* points : {&f.fillet, &f.involute}) {
        for (auto& p : *points) {
            p.radius = project(p.radius);
            p.angle /= std::cos(delta);
        }
    }
    f.rootAngle /= std::cos(delta);
    f.rootRadius = project(f.rootRadius);
    f.tipRadius = project(f.tipRadius);

    const double shorten = (cone - s.width) / cone; // The small end is the large one, closer to the origin
    if (shorten <= 0.0 || inner.u <= 0.0) {
        return Made::Failure("The gear is too small for the length of its teeth");
    }
    // The faces are built one by one. Cutting the teeth out of a blank takes seconds.
    const auto gear = kernel::ExtrudeTowardsOrigin(Around(f, t.teeth), plane, tip, inner, shorten);
    return Finish(gear, body, 2.0 * inner.u * shorten, shorten * inner.v, inner.v);
}

Made MakeWorm(const GearSpec& s, const Pair& pair, const GearBody& body) {
    const double m = s.module;
    const double r = 0.5 * pair.facts.pitchDiameter;
    const double turnPerLength = 2.0 * kPi / pair.lead;
    const double tangent = std::tan(s.pressureAngle * kDegree);
    Flank flank;
    flank.rootRadius = 0.5 * pair.facts.rootDiameter;
    flank.tipRadius = 0.5 * pair.facts.tipDiameter;
    constexpr int kPoints = 8;
    for (int i = 0; i <= kPoints; ++i) {
        const double radius = flank.rootRadius + (flank.tipRadius - flank.rootRadius) * i / kPoints;
        // The flank is straight in a cut along the axis.
        const double halfGap = 0.25 * kPi * m + 0.25 * s.backlash + (radius - r) * tangent;
        flank.involute.push_back({radius, halfGap * turnPerLength});
    }
    if (flank.involute.front().angle <= 0.0 || flank.involute.back().angle * s.teeth >= kPi) {
        return Made::Failure("The pressure angle is too large for the threads of the worm");
    }
    flank.rootAngle = flank.involute.front().angle;
    const double turn = (s.helixAngle < 0.0 ? -1.0 : 1.0) * pair.wormLength * turnPerLength / kDegree;
    // Half way up, a gap faces the wheel.
    return Finish(Turned(kernel::ExtrudeOutline(Around(flank, s.teeth), pair.wormLength, turn), -0.5 * turn), body,
                  pair.facts.rootDiameter, 0.0, pair.wormLength);
}

Made MakeRack(const GearSpec& s, const Pair& pair) {
    const double m = s.module;
    const double pitch = kPi * m / std::cos(s.helixAngle * kDegree);
    const double tangent = std::tan(TransverseAngle(s.pressureAngle, s.helixAngle));
    const double line = pair.facts.centerDistance; // Where the pitch line lies
    const double tip = line - m;
    const double root = line + 1.25 * m;
    const double half = 0.25 * pitch - 0.25 * s.backlash;
    const double rim = s.rim > 0.0 ? s.rim : kDefaultRim * m;
    const double slant = s.width * std::tan(s.helixAngle * kDegree);
    const int extra = static_cast<int>(std::ceil(std::abs(slant) / pitch));
    const int before = s.matingTeeth / 2;
    const double from = (-before - 0.5) * pitch;
    const double to = (s.matingTeeth - before - 0.5) * pitch;
    std::vector<Vec2> corners{{root + rim, from - extra * pitch}};
    corners.push_back({root, corners.front().v});
    for (int i = -before - extra; i < s.matingTeeth - before + extra; ++i) {
        const double middle = i * pitch;
        const double wide = half + 1.25 * m * tangent;
        const double narrow = half - m * tangent;
        corners.push_back({root, middle - wide});
        corners.push_back({tip, middle - narrow});
        corners.push_back({tip, middle + narrow});
        corners.push_back({root, middle + wide});
    }
    corners.push_back({root, to + extra * pitch});
    corners.push_back({root + rim, to + extra * pitch});
    const auto face = KernelAdapter::MakePolygonFace(corners);
    const auto rack = face ? kernel::ExtrudeFaces(face.value, {0.0, slant, s.width}) : face;
    if (!rack || extra == 0) {
        return rack;
    }
    const auto ends = KernelAdapter::MakeBox(root + rim - tip + 2.0, to - from, s.width + 2.0, {tip - 1.0, from, -1.0});
    return ends ? KernelAdapter::Boolean(rack.value, ends.value, BooleanOp::Common) : ends;
}

} // namespace

Result<std::vector<ProfileCurve>> ToothOutline(const ToothSpec& spec) {
    using Out = Result<std::vector<ProfileCurve>>;
    const auto flank = CutFlank(CutOf(spec));
    return flank ? Out::Success(Around(flank.value, spec.teeth)) : Out::Failure(flank.error);
}

Result<GearFacts> DescribeGears(const GearSpec& spec) {
    const auto pair = Plan(spec);
    return pair ? Result<GearFacts>::Success(pair.value.facts) : Result<GearFacts>::Failure(pair.error);
}

Made MakeGear(const GearSpec& spec, const GearBody& body) {
    const auto planned = Plan(spec);
    if (!planned) {
        return Made::Failure(planned.error);
    }
    const Pair& pair = planned.value;
    if (spec.kind == GearKind::Worm) {
        return MakeWorm(spec, pair, body);
    }
    if (spec.kind == GearKind::Bevel) {
        const double back = BevelPlace(spec, pair.first, pair.pitchCone, BevelBack(spec, pair.first, pair.pitchCone)).v;
        const auto gear = MakeBevel(spec, pair.first, pair.pitchCone, body);
        // Upside down, so that it stands on its back.
        return gear ? kernel::PlaceOnFrame(gear.value, {{0.0, 0.0, back}, {0.0, 0.0, -1.0}, {1.0, 0.0, 0.0}}) : gear;
    }
    return Finish(MakeTeeth(pair.first, spec.width), body, pair.facts.rootDiameter, 0.0, spec.width);
}

Made MakeMatingGear(const GearSpec& spec, const GearBody& body) {
    const auto planned = Plan(spec);
    if (!planned) {
        return Made::Failure(planned.error);
    }
    const Pair& pair = planned.value;
    const double distance = pair.facts.centerDistance;
    const double halfPitch = 180.0 / spec.matingTeeth;
    switch (spec.kind) {
    case GearKind::Cylindrical: {
        const auto gear = Finish(MakeTeeth(pair.mating, spec.width), body, pair.facts.matingRootDiameter, 0.0, spec.width);
        return Moved(Turned(gear, 180.0 - halfPitch), {distance, 0.0, 0.0});
    }
    case GearKind::Internal: {
        const auto hole = MakeTeeth(pair.mating, spec.width);
        const double rim = spec.rim > 0.0 ? spec.rim : kDefaultRim * spec.module;
        const auto ring = KernelAdapter::MakeCylinder(0.5 * pair.facts.matingRootDiameter + rim, spec.width);
        if (!hole || !ring) {
            return hole ? ring : hole;
        }
        return Moved(KernelAdapter::Boolean(ring.value, hole.value, BooleanOp::Cut), {-distance, 0.0, 0.0});
    }
    case GearKind::Rack: return MakeRack(spec, pair);
    case GearKind::Bevel: {
        const double back = BevelPlace(spec, pair.first, pair.pitchCone, BevelBack(spec, pair.first, pair.pitchCone)).v;
        const auto gear = Turned(MakeBevel(spec, pair.mating, pair.matingPitchCone, body), halfPitch);
        const double sigma = spec.shaftAngle * kDegree;
        return gear ? kernel::PlaceOnFrame(gear.value, {{0.0, 0.0, back},
                                                        {std::sin(sigma), 0.0, -std::cos(sigma)},
                                                        {-std::cos(sigma), 0.0, -std::sin(sigma)}})
                    : gear;
    }
    case GearKind::Worm: {
        const auto gear = Finish(MakeTeeth(pair.mating, spec.width), body, pair.facts.matingRootDiameter, 0.0, spec.width);
        // Half way through its width, a tooth points at the worm.
        const auto ready = Moved(Turned(gear, 180.0 - halfPitch - 0.5 * TurnOver(pair.mating, spec.width)),
                                 {0.0, 0.0, -0.5 * spec.width});
        return ready ? kernel::PlaceOnFrame(ready.value, {{distance, 0.0, 0.5 * pair.wormLength}, {0.0, 1.0, 0.0}, {1.0, 0.0, 0.0}})
                     : ready;
    }
    }
    return Made::Failure("Unknown kind of gear");
}

} // namespace spark3d::generators
