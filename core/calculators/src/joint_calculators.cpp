// Bolts, welds, fits, press fits, keys, splines and screws that move things.
#include "calculator_parts.hpp"

#include "spark3d/generators/bolts.hpp"
#include "spark3d/generators/keyways.hpp"
#include "spark3d/generators/splines.hpp"
#include "spark3d/mbd/tolerances.hpp"

#include <algorithm>
#include <array>

namespace spark3d::calculators {

namespace {

constexpr std::array kHoleFits{"H6", "H7", "H8", "H9", "H11", "G7", "F8", "N7", "P7"};
constexpr std::array kShaftFits{"g6", "h6", "f7", "h7", "h9", "e8", "d9", "c11", "js6", "k6", "m6", "n6", "p6", "r6", "s6"};

std::vector<std::string> Names(auto begin, auto end) { return {begin, end}; }

Outcome BoltedJoint(const Values& values) {
    const In in(values);
    const auto& size = generators::BoltSizes()[static_cast<std::size_t>(in.Whole("size"))];
    const auto strength = generators::StrengthOf(size, static_cast<generators::BoltClass>(in.Whole("grade")));
    const double d = size.diameter;
    const double n = in["count"];
    const double grip = in["grip"];
    const double preload = in["tightness"] / 100.0 * strength.proofLoad;
    // Bolt and plates as springs. The plates carry the load in a cone of 30 degrees below the head.
    constexpr double kSteel = 210000.0;
    const double bolt = strength.stressArea * kSteel / (grip + 0.8 * d);
    const double cone = 0.5774 * grip;
    const double plates = 0.5774 * kPi * in["elasticity"] * d / (2.0 * std::log(5.0 * (cone + 0.5 * d) / (cone + 2.5 * d)));
    const double share = bolt / (bolt + plates);
    const double pull = in["pull"] / n;
    const double shear = in["shear"] / n;
    const double most = preload + share * pull;
    const double clamp = preload - (1.0 - share) * pull;
    const double wanted = in["wanted"];
    Answer a;
    a.outputs = {Out("Preload of each bolt", preload / 1000.0, "kN"), Out("Torque to tighten it", in["friction"] * preload * d / 1000.0, "N m"),
                 Out("Share of the load that the bolt takes", 100.0 * share, "%"), Out("Largest force in a bolt", most / 1000.0, "kN"),
                 AtMost("Part of the proof load", 100.0 * most / strength.proofLoad, "%", 100.0),
                 {"Clamping force that is left", clamp / 1000.0, "kN", clamp > 0.0 ? Verdict::Good : Verdict::Bad, {}}};
    if (pull > 0.0) {
        a.outputs.push_back(Safety("Safety against the plates parting", preload / ((1.0 - share) * pull), wanted));
    }
    if (shear > 0.0) {
        a.outputs.push_back(Safety("Safety against slipping", std::max(clamp, 0.0) * in["grip_friction"] / shear, wanted));
    }
    if (share * pull > 0.0) {
        a.outputs.push_back(Out("Changing stress, if the load comes and goes", 0.5 * share * pull / strength.stressArea, "MPa"));
        a.notes.push_back("Threads survive a changing stress of about 40 to 60 MPa.");
    }
    return Outcome::Success(std::move(a));
}

Outcome Weld(const Values& values) {
    const In in(values);
    constexpr std::array kTensile{360.0, 430.0, 510.0};
    constexpr std::array kFactor{0.80, 0.85, 0.90};
    const auto steel = static_cast<std::size_t>(in.Whole("steel"));
    const double throat = in["throat"];
    const double length = in["length"];
    const double usable = length - 2.0 * throat; // The two ends don't count
    if (usable < std::max(30.0, 6.0 * throat)) {
        return Outcome::Failure("The weld is too short to count. It needs 30 mm, or six times its throat, without the two ends");
    }
    const double area = throat * usable * in["count"];
    const double along = in["along"] / area;
    const double across = in["across"] / area;
    // A force across the seam pulls and shears its throat, which lies at 45 degrees.
    const double normal = across / std::numbers::sqrt2;
    const double combined = std::sqrt(normal * normal + 3.0 * (normal * normal + along * along));
    const double limit = kTensile[steel] / (kFactor[steel] * 1.25);
    const double highest = 0.9 * kTensile[steel] / 1.25;
    Answer a;
    a.outputs = {Out("Length that counts", usable, "mm"), Out("Combined stress", combined, "MPa"), Out("Stress that is allowed", limit, "MPa"),
                 AtMost("Used", 100.0 * std::max(combined / limit, normal / highest), "%", 100.0)};
    a.notes.push_back("The forces must be the design loads, with their safety factors in them. Loads that change need a check of fatigue.");
    if (throat < 3.0) {
        a.notes.push_back("EN 1993-1-8 asks for a throat of at least 3 mm.");
    }
    return Outcome::Success(std::move(a));
}

Outcome Fit(const Values& values) {
    const In in(values);
    const double size = in["diameter"];
    const auto hole = mbd::FitLimits(kHoleFits[static_cast<std::size_t>(in.Whole("hole"))], size);
    const auto shaft = mbd::FitLimits(kShaftFits[static_cast<std::size_t>(in.Whole("shaft"))], size);
    if (!hole || !shaft) {
        return Outcome::Failure(hole ? shaft.error : hole.error);
    }
    const double most = hole.value.upper - shaft.value.lower;
    const double least = hole.value.lower - shaft.value.upper;
    constexpr double kMicro = 1000.0;
    const std::string micro = "\u00B5m";
    Answer a;
    a.outputs = {Out("Hole, upper limit", hole.value.upper * kMicro, micro), Out("Hole, lower limit", hole.value.lower * kMicro, micro),
                 Out("Shaft, upper limit", shaft.value.upper * kMicro, micro), Out("Shaft, lower limit", shaft.value.lower * kMicro, micro),
                 Out(most >= 0.0 ? "Largest clearance" : "Smallest interference", std::abs(most) * kMicro, micro),
                 Out(least >= 0.0 ? "Smallest clearance" : "Largest interference", std::abs(least) * kMicro, micro),
                 {"Kind of fit", 0.0, {}, Verdict::None, least >= 0.0 ? "Always loose" : most <= 0.0 ? "Always tight" : "Loose or tight"}};
    return Outcome::Success(std::move(a));
}

Outcome PressFit(const Values& values) {
    const In in(values);
    const double d = in["diameter"];
    const double D = in["outer"];
    const double bore = in["bore"];
    if (D <= d || bore >= d) {
        return Outcome::Failure("The hub must be larger than the shaft, and the bore of the shaft smaller");
    }
    const double E = in["elasticity"];
    const double Es = in["shaft_elasticity"];
    const double hub = (D * D + d * d) / (D * D - d * d);
    const double shaft = (d * d + bore * bore) / (d * d - bore * bore);
    const auto pressure = [&](double interference) { return interference / (d * ((hub + kPoisson) / E + (shaft - kPoisson) / Es)); };
    const double least = pressure(in["least"]);
    const double most = pressure(std::max(in["least"], in["most"]));
    const double L = in["length"];
    const double friction = in["friction"];
    const double around = most * hub;
    const double hubStress = std::sqrt(around * around + around * most + most * most);
    const double shaftStress = bore > 0.0 ? 2.0 * most * d * d / (d * d - bore * bore) : most;
    const double wanted = in["wanted"];
    Answer a;
    a.outputs = {Out("Smallest pressure in the joint", least, "MPa"), Out("Largest pressure in the joint", most, "MPa"),
                 Out("Torque that it holds", friction * least * kPi * d * d * L / 2000.0, "N m"),
                 Out("Force that it holds", friction * least * kPi * d * L / 1000.0, "kN"),
                 Out("Force to press it on", friction * most * kPi * d * L / 1000.0, "kN"), Out("Stress in the hub", hubStress, "MPa"),
                 Safety("Safety of the hub", in["yield"] / hubStress, wanted), Out("Stress in the shaft", shaftStress, "MPa"),
                 Out("Heat the hub by, to slip it on", (std::max(in["least"], in["most"]) + 0.001 * d) / (in["expansion"] * 1.0e-6 * d), "K")};
    a.notes.push_back("Rough surfaces lose a part of the interference when they are pressed together: about 0.8 times the sum of their Rz.");
    return Outcome::Success(std::move(a));
}

Outcome Key(const Values& values) {
    const In in(values);
    const double d = in["diameter"];
    const double torque = in["torque"] * 1000.0;
    const double L = in["length"];
    const double wanted = in["wanted"];
    Answer a;
    if (in.Whole("kind") == 0) {
        const auto key = generators::KeyForShaft(d);
        if (!key) {
            return Outcome::Failure("DIN 6885 has keys for shafts from more than 6 to 130 mm");
        }
        const double straight = L - key->width; // Without the round ends
        if (straight <= 0.0) {
            return Outcome::Failure("The key must be longer than it is wide, which is " + std::to_string(std::lround(key->width)) + " mm");
        }
        const double force = 2.0 * torque / d;
        const double n = in["count"];
        const double share = n > 1.5 ? 0.75 : 1.0; // Two keys never carry the same
        const double pressure = force / ((key->height - key->shaftDepth) * straight * n * share);
        const double shear = force / (key->width * straight * n * share);
        a.outputs = {Out("Key, width", key->width, "mm"), Out("Key, height", key->height, "mm"), Out("Force on the key", force, "N"),
                     Out("Pressure on the side", pressure, "MPa"), Safety("Safety of the side", in["yield"] / pressure, wanted),
                     Out("Shear stress in the key", shear, "MPa"), Safety("Safety against shear", in["yield"] / std::sqrt(3.0) / shear, wanted)};
    } else {
        generators::SplineSpec spec;
        spec.size = in.Whole("spline");
        const auto facts = generators::DescribeSpline(spec);
        if (!facts) {
            return Outcome::Failure(facts.error);
        }
        const double middle = 0.25 * (facts.value.shaftOuter + facts.value.shaftInner);
        const double pressure = torque / (middle * facts.value.contact * L * facts.value.teeth * 0.75);
        a.outputs = {Out("Outer diameter", facts.value.shaftOuter, "mm"), Out("Pressure on the teeth", pressure, "MPa"),
                     Safety("Safety of the teeth", in["yield"] / pressure, wanted)};
        a.notes.push_back("Three quarters of the teeth carry the load. A hub that slides under load should stay below about 20 MPa.");
    }
    return Outcome::Success(std::move(a));
}

Outcome PowerScrew(const Values& values) {
    const In in(values);
    const double d = in["diameter"];
    const double p = in["pitch"];
    if (p >= 0.5 * d) {
        return Outcome::Failure("The pitch is too large for this diameter");
    }
    const double lead = p * in["starts"];
    const double middle = d - 0.5 * p;
    const double F = in["force"];
    const double mu = in["friction"] / std::cos(15.0 * kPi / 180.0); // Trapezoidal thread, 30 degrees
    const double turned = kPi * middle;
    if (turned <= mu * lead) {
        return Outcome::Failure("The screw jams with this lead and friction");
    }
    const double collar = 0.5 * F * in["collar_friction"] * in["collar"];
    const double up = 0.5 * F * middle * (lead + mu * turned) / (turned - mu * lead) + collar;
    const double down = 0.5 * F * middle * (mu * turned - lead) / (turned + mu * lead) + collar;
    const double core = d - p;
    const double axial = 4.0 * F / (kPi * core * core);
    const double twist = 16.0 * up / (kPi * core * core * core);
    const double stress = std::sqrt(axial * axial + 3.0 * twist * twist);
    Answer a;
    a.outputs = {Out("Torque to raise the load", up / 1000.0, "N m"), Out("Torque to lower it", down / 1000.0, "N m"),
                 Out("Efficiency", 100.0 * F * lead / (2.0 * kPi * up), "%"),
                 {"Holds the load by itself", 0.0, {}, Verdict::None, down >= 0.0 ? "Yes" : "No, it needs a brake"},
                 Out("Power at this speed", up * in["speed"] * kPi / 30.0 / 1.0e6, "kW"), Out("Speed of the load", lead * in["speed"] / 60.0, "mm/s"),
                 Out("Stress in the core", stress, "MPa"), Safety("Safety against yielding", in["yield"] / stress, in["wanted"]),
                 AtMost("Pressure in the nut", F * p / (kPi * middle * 0.5 * p * in["nut"]), "MPa", in["allowed"])};
    a.notes.push_back("A long screw under pressure can also buckle: see Column.");
    return Outcome::Success(std::move(a));
}

} // namespace

std::vector<Calculator> JointCalculators() {
    std::vector<Calculator> all;
    std::vector<std::string> bolts;
    int usual = 0;
    for (const auto& size : generators::BoltSizes()) {
        if (size.diameter == 10.0) {
            usual = static_cast<int>(bolts.size());
        }
        bolts.push_back(generators::BoltThreadName(size));
    }
    all.push_back({"bolts", "Bolted Joint", "How bolts hold two plates together that are pulled apart or shifted.",
                   "  C = kb / (kb + kp), kb = As E / (grip + 0.8 d)\n"
                   "  kp = 0.5774 pi E d / (2 ln(5 (0.5774 l + 0.5 d) / (0.5774 l + 2.5 d))), Shigley\n"
                   "  Bolt = preload + C F, clamp = preload - (1 - C) F\n  Torque = k preload d",
                   {Choice("size", "Bolt", bolts, usual), Choice("grade", "Strength class", {"8.8 (SAE grade 5)", "10.9 (SAE grade 8)", "12.9 (ASTM A574)"}),
                    Number("count", "Bolts", "", 4.0, 1.0, 1000.0), Number("grip", "Thickness of the plates together", "mm", 30.0, 0.1),
                    Tip(Number("pull", "Force that pulls them apart", "N", 20000.0), "On all bolts together"),
                    Tip(Number("shear", "Force that shifts them", "N", 0.0), "On all bolts together"),
                    Number("tightness", "Preload, of the proof load", "%", 75.0, 1.0, 100.0),
                    Tip(Number("friction", "Factor of the torque", "", 0.2, 0.05, 1.0), "About 0.2 when dry and 0.15 with oil"),
                    Number("grip_friction", "Friction between the plates", "", 0.15, 0.0, 2.0),
                    Tip(Elasticity(), "Of the plates. The bolts are of steel"), Wanted()},
                   BoltedJoint});

    all.push_back({"weld", "Fillet Weld", "The stress in fillet welds, after EN 1993-1-8.",
                   "  Across: normal = shear = F / (sqrt(2) a l)\n  Along: shear = F / (a l), l = length - 2 a\n"
                   "  sqrt(normal^2 + 3 (shear^2 + along^2)) <= fu / (beta 1.25)\n  beta = 0.80, 0.85, 0.90 for S235, S275, S355",
                   {Choice("steel", "Steel", {"S235", "S275", "S355"}), Tip(Number("throat", "Throat", "mm", 4.0, 0.5, 100.0), "The thickness of the weld. It is 0.7 times the leg"),
                    Number("length", "Length of each weld", "mm", 100.0, 1.0), Number("count", "Welds", "", 2.0, 1.0, 1000.0),
                    Number("along", "Force along the welds", "N", 0.0), Number("across", "Force across the welds", "N", 50000.0)},
                   Weld});

    all.push_back({"fit", "Limits and Fits", "How loose or tight a shaft sits in a hole, after ISO 286.",
                   "  Clearance = hole - shaft, with the limits of ISO 286-1 up to 500 mm",
                   {Number("diameter", "Diameter", "mm", 20.0, 1.0, 500.0, Source::FaceDiameter),
                    Choice("hole", "Hole", Names(kHoleFits.begin(), kHoleFits.end()), 1), Choice("shaft", "Shaft", Names(kShaftFits.begin(), kShaftFits.end()), 0)},
                   Fit});

    all.push_back({"press_fit", "Press Fit", "What a hub that is pressed or shrunk onto a shaft can hold.",
                   "  Formulas of Lam\u00E9: p = z / (d ((Kh + v) / Eh + (Ks - v) / Es))\n"
                   "  Kh = (D^2 + d^2) / (D^2 - d^2), Ks = (d^2 + b^2) / (d^2 - b^2)\n  Torque = friction p pi d^2 L / 2",
                   {Number("diameter", "Diameter of the joint", "mm", 40.0, kLeastLength, 1.0e9, Source::FaceDiameter), Number("outer", "Outer diameter of the hub", "mm", 70.0, kLeastLength),
                    Number("bore", "Bore of the shaft", "mm", 0.0), Number("length", "Length", "mm", 40.0, kLeastLength),
                    Tip(Number("least", "Smallest interference", "mm", 0.018, 1.0e-6, 10.0), "See Limits and Fits"), Number("most", "Largest interference", "mm", 0.059, 1.0e-6, 10.0),
                    Number("friction", "Friction", "", 0.12, 0.001, 2.0), Yield(), Elasticity(),
                    Number("shaft_elasticity", "Modulus of elasticity, shaft", "MPa", 210000.0, 0.1, 2.0e6),
                    Number("expansion", "Expansion of the hub", "\u00B5m/(m K)", 11.5, 0.01, 1000.0), Wanted(1.2)},
                   PressFit});

    std::vector<std::string> splines;
    for (const auto& s : generators::ParallelSplines()) {
        splines.push_back(s.Name());
    }
    all.push_back({"key", "Key and Spline", "Pressure and shear in the key or spline that turns a hub.",
                   "  Key: F = 2 T / d, pressure = F / ((h - t1) (L - b)), shear = F / (b (L - b))\n"
                   "  Two keys carry 1.5 times as much as one\n  Spline: pressure = T / (rm h L z 0.75)",
                   {Choice("kind", "Type", {"Parallel key (DIN 6885)", "Spline (ISO 14)"}),
                    When(Number("diameter", "Shaft diameter", "mm", 30.0, kLeastLength, 1.0e9, Source::FaceDiameter), "kind", {0}),
                    When(Number("count", "Keys", "", 1.0, 1.0, 2.0), "kind", {0}), When(Choice("spline", "Size", splines), "kind", {1}),
                    Number("torque", "Torque", "N m", 100.0, 1.0e-9), Number("length", "Length", "mm", 40.0, kLeastLength),
                    Tip(Yield(), "Of the weakest of hub, key and shaft"), Wanted()},
                   Key});

    all.push_back({"screw", "Power Screw", "Torque, efficiency and strength of a trapezoidal screw that moves a load.",
                   "  Raise = F dm / 2 (l + pi m dm) / (pi dm - m l) + collar, m = friction / cos 15\n"
                   "  Core diameter = d - p, dm = d - p / 2\n  Pressure in the nut = F p / (pi dm (p / 2) length)",
                   {Number("force", "Load", "N", 10000.0, 1.0e-6), Number("diameter", "Outer diameter", "mm", 30.0, kLeastLength, 1.0e9, Source::FaceDiameter),
                    Number("pitch", "Pitch", "mm", 6.0, kLeastLength), Number("starts", "Threads side by side", "", 1.0, 1.0, 12.0),
                    Number("nut", "Length of the nut", "mm", 45.0, kLeastLength), Number("speed", "Speed", "rpm", 60.0),
                    Tip(Number("friction", "Friction in the thread", "", 0.12, 0.0, 1.0), "About 0.12 for steel in bronze with grease"),
                    Tip(Number("collar", "Collar, middle diameter", "mm", 0.0), "Where the screw rests on its bearing. 0 for a ball bearing"),
                    Number("collar_friction", "Friction of the collar", "", 0.12, 0.0, 1.0), Number("allowed", "Allowed pressure in the nut", "MPa", 10.0, 0.01), Yield(), Wanted(2.0)},
                   PowerScrew});
    return all;
}

} // namespace spark3d::calculators
