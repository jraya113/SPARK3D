// Gears, bearings, belts, chains, clutches and brakes.
#include "calculator_parts.hpp"

#include "spark3d/generators/drives.hpp"

#include <algorithm>
#include <array>

namespace spark3d::calculators {

namespace {

/// In N m, from kW and turns per minute.
double TorqueOf(double power, double speed) { return power * 1000.0 / (speed * kPi / 30.0); }

Outcome Gears(const Values& values) {
    const In in(values);
    const double m = in["module"];
    const double z1 = in["teeth"];
    const double z2 = in["teeth2"];
    const double b = in["width"];
    const double d1 = m * z1;
    const double speed = in["speed"];
    const double torque = TorqueOf(in["power"], speed);
    const double force = 2000.0 * torque / d1;
    const double velocity = kPi * d1 * speed / 60000.0;
    const double dynamic = in.Whole("quality") == 0 ? (6.1 + velocity) / 6.1 : std::sqrt((5.56 + std::sqrt(velocity)) / 5.56);
    const double load = force * in["service"] * dynamic;
    constexpr double kAngle = 20.0 * kPi / 180.0;
    const auto root = [&](double z) { return load / (b * m * kPi * (0.154 - 0.912 / z)); };
    // Two cylinders of steel that touch at the pitch point
    const double zone = std::sqrt(2.0 / (std::cos(kAngle) * std::cos(kAngle) * std::tan(kAngle)));
    const double contact = 189.8 * zone * std::sqrt(load / (b * d1) * (z2 / z1 + 1.0) / (z2 / z1));
    const double wanted = in["wanted"];
    Answer a;
    a.outputs = {Out("Torque, first gear", torque, "N m"), Out("Torque, second gear", torque * z2 / z1, "N m"), Out("Speed, second gear", speed * z1 / z2, "rpm"),
                 Out("Center distance", 0.5 * m * (z1 + z2), "mm"), Out("Force on the teeth", force, "N"),
                 Out("Force on the bearings", force / std::cos(kAngle), "N"), Out("Speed at the pitch circle", velocity, "m/s"),
                 Out("Bending stress, first gear", root(z1), "MPa"), Out("Bending stress, second gear", root(z2), "MPa"),
                 Safety("Safety of the tooth roots", in["root"] / std::max(root(z1), root(z2)), wanted), Out("Contact stress", contact, "MPa"),
                 Safety("Safety of the flanks (at least 1)", in["flank"] / contact, 1.0)};
    if (b > 16.0 * m || b < 8.0 * m) {
        a.notes.push_back("The width of gears is usually 8 to 16 times the module.");
    }
    if (std::min(z1, z2) < 17.0) {
        a.notes.push_back("Gears with fewer than 17 teeth need a profile shift, or their roots are undercut.");
    }
    a.notes.push_back("A first check for spur gears of steel, not a proof after ISO 6336 or AGMA 2001.");
    return Outcome::Success(std::move(a));
}

Outcome Bearing(const Values& values) {
    const In in(values);
    const double radial = in["radial"];
    const double axial = in["axial"];
    const bool ball = in.Whole("kind") == 0;
    if (radial + axial <= 0.0) {
        return Outcome::Failure("The bearing needs a load");
    }
    if (!ball && axial > 0.0) {
        return Outcome::Failure("A cylindrical roller bearing takes no force along the shaft");
    }
    const double dynamicRating = in["dynamic"] * 1000.0;
    const double staticRating = in["static"] * 1000.0;
    // Fa / C0, the limit e and the factor Y
    static constexpr std::array<std::array<double, 3>, 9> kFactors{{{0.014, 0.19, 2.30}, {0.028, 0.22, 1.99}, {0.056, 0.26, 1.71}, {0.084, 0.28, 1.55}, {0.11, 0.30, 1.45}, {0.17, 0.34, 1.31}, {0.28, 0.38, 1.15}, {0.42, 0.42, 1.04}, {0.56, 0.44, 1.00}}};
    double equivalent = radial;
    if (axial > 0.0) {
        const double part = std::clamp(axial / staticRating, kFactors.front()[0], kFactors.back()[0]);
        std::size_t i = 1;
        while (i + 1 < kFactors.size() && kFactors[i][0] < part) {
            ++i;
        }
        const double t = (part - kFactors[i - 1][0]) / (kFactors[i][0] - kFactors[i - 1][0]);
        const double limit = std::lerp(kFactors[i - 1][1], kFactors[i][1], t);
        if (axial > limit * radial) {
            equivalent = std::max(radial, 0.56 * radial + std::lerp(kFactors[i - 1][2], kFactors[i][2], t) * axial);
        }
    }
    constexpr std::array kReliability{1.0, 0.64, 0.55, 0.47, 0.37, 0.25};
    const double turns = kReliability[static_cast<std::size_t>(in.Whole("reliability"))] * std::pow(dynamicRating / equivalent, ball ? 3.0 : 10.0 / 3.0);
    const double hours = turns * 1.0e6 / (60.0 * in["speed"]);
    const double resting = std::max(radial, ball ? 0.6 * radial + 0.5 * axial : radial);
    Answer a;
    a.outputs = {Out("Load that counts", equivalent, "N"), Out("Life", turns, "million turns"),
                 {"Life in hours", hours, "h", hours >= in["hours"] ? Verdict::Good : Verdict::Bad, {}},
                 Out("Rating C that these hours need", dynamicRating * std::pow(in["hours"] / hours, ball ? 1.0 / 3.0 : 0.3) / 1000.0, "kN"),
                 Safety("Safety when it stands still", staticRating / resting, 1.0)};
    if (equivalent > 0.5 * dynamicRating) {
        a.notes.push_back("The load is more than half the rating C. The formula is not reliable then.");
    }
    if (axial > 0.5 * staticRating) {
        a.notes.push_back("The force along the shaft should not be more than half the rating C0.");
    }
    a.notes.push_back("Take C and C0 from the catalog of the maker.");
    return Outcome::Success(std::move(a));
}

Outcome Belt(const Values& values) {
    const In in(values);
    const double d1 = in["diameter"];
    const double d2 = in["diameter2"];
    const double distance = in["distance"];
    if (distance <= 0.5 * (d1 + d2)) {
        return Outcome::Failure("The pulleys touch each other. Move them apart");
    }
    const double wrap = kPi - 2.0 * std::asin(std::abs(d2 - d1) / (2.0 * distance)); // Of the smaller one
    const double speed = kPi * d1 * in["speed"] / 60000.0;
    const double pull = 1000.0 * in["power"] * in["service"] / speed;
    const double friction = in.Whole("kind") == 0 ? in["friction"] : in["friction"] / std::sin(in["groove"] * kPi / 360.0);
    const double ratio = std::exp(friction * wrap);
    const double centrifugal = in["mass"] * speed * speed;
    const double tight = pull * ratio / (ratio - 1.0) + centrifugal;
    const double slack = tight - pull;
    Answer a;
    a.outputs = {Out("Speed of the belt", speed, "m/s"), Out("Ratio 1 :", d2 / d1), Out("Speed, second pulley", in["speed"] * d1 / d2, "rpm"),
                 Out("Wrap of the smaller pulley", wrap * 180.0 / kPi, "\u00B0"), Out("Length of the belt", 2.0 * distance * std::sin(0.5 * wrap) + 0.5 * kPi * (d1 + d2) + (kPi - wrap) * 0.5 * std::abs(d2 - d1), "mm"),
                 Out("Pull that turns the pulley", pull, "N"), Out("Tension, tight side", tight, "N"), Out("Tension, slack side", slack, "N"),
                 Out("Tension at rest", 0.5 * (tight + slack), "N"),
                 Out("Force on the shaft, at rest", (tight + slack) * std::sin(0.5 * wrap), "N")};
    if (speed > 30.0) {
        a.notes.push_back("Above about 30 m/s pulleys have to be balanced carefully, and many belts are not made for it.");
    }
    if (wrap < 2.0 * kPi / 3.0) {
        a.notes.push_back("The small pulley is wrapped by less than 120 degrees. A tensioner or a longer distance helps.");
    }
    a.notes.push_back("The power that one belt can carry is in the tables of its maker.");
    return Outcome::Success(std::move(a));
}

Outcome Chain(const Values& values) {
    const In in(values);
    generators::DriveSpec spec;
    spec.kind = generators::DriveKind::Chain;
    spec.size = in.Whole("size");
    spec.teeth = in.Whole("teeth");
    spec.matingTeeth = in.Whole("teeth2");
    spec.centerDistance = in["distance"];
    spec.strands = in.Whole("strands");
    const auto facts = generators::DescribeDrive(spec);
    if (!facts) {
        return Outcome::Failure(facts.error);
    }
    const double pitch = facts.value.length / facts.value.pitches;
    const double speed = spec.teeth * pitch * in["speed"] / 60000.0;
    const double pull = 1000.0 * in["power"] / speed;
    const double most = pull * in["service"] + in["mass"] * speed * speed;
    Answer a;
    a.outputs = {Out("Pitch", pitch, "mm"), Out("Links", facts.value.pitches), Out("Center distance", facts.value.centerDistance, "mm"),
                 Out("Speed of the chain", speed, "m/s"), Out("Speed, second sprocket", in["speed"] / facts.value.ratio, "rpm"), Out("Pull in the chain", pull, "N"),
                 Out("Largest pull", most, "N"), Out("Breaking load", facts.value.breakingLoad / 1000.0, "kN"),
                 Safety("Safety against breaking", facts.value.breakingLoad / most, in["wanted"]),
                 Out("Speed changes by, as links bend", 100.0 * (1.0 - std::cos(kPi / spec.teeth)), "%")};
    if (!facts.value.note.empty()) {
        a.notes.push_back(facts.value.note);
    }
    a.notes.push_back("Chains wear out before they break. The makers show the power for a normal life in their charts.");
    return Outcome::Success(std::move(a));
}

Outcome Clutch(const Values& values) {
    const In in(values);
    const double inner = 0.5 * in["inner"];
    const double outer = 0.5 * in["outer"];
    if (inner >= outer) {
        return Outcome::Failure("The outer diameter must be larger than the inner one");
    }
    const double torque = in["faces"] * in["friction"] * in["force"] * 0.5 * (inner + outer) / 1000.0;
    const double omega = in["speed"] * kPi / 30.0;
    const double net = torque - in["load"];
    Answer a;
    a.outputs = {Safety("Torque that it holds", torque, in["load"]), AtMost("Largest pressure", in["force"] / (2.0 * kPi * inner * (outer - inner)), "MPa", in["allowed"])};
    a.outputs.front().unit = "N m";
    if (net <= 0.0) {
        a.notes.push_back("The disc slips under this load.");
        return Outcome::Success(std::move(a));
    }
    const double time = in["inertia"] * omega / net;
    a.outputs.push_back(Out("Time to start or stop", time, "s"));
    a.outputs.push_back(Out("Heat each time", 0.5 * torque * omega * time / 1000.0, "kJ"));
    return Outcome::Success(std::move(a));
}

} // namespace

std::vector<Calculator> DriveCalculators() {
    std::vector<Calculator> all;
    all.push_back({"gears", "Spur Gears", "Bending of the teeth and pressure between the flanks of two spur gears.",
                   "  Ft = 2 T / d, Kv = (6.1 + v) / 6.1 for cut and sqrt((5.56 + sqrt(v)) / 5.56) for ground teeth\n"
                   "  Bending (Lewis): Ft Ka Kv / (b m Y), Y = pi (0.154 - 0.912 / z)\n"
                   "  Contact (Hertz): 189.8 Zh sqrt(Ft Ka Kv (u + 1) / (b d1 u))",
                   {Number("module", "Module", "mm", 2.0, 0.05, 100.0), Number("teeth", "Teeth, first gear", "", 20.0, 12.0, 1000.0), Number("teeth2", "Teeth, second gear", "", 40.0, 12.0, 1000.0),
                    Number("width", "Width", "mm", 20.0, kLeastLength), Number("power", "Power", "kW", 1.0, 1.0e-9), Number("speed", "Speed, first gear", "rpm", 1000.0, 1.0e-3),
                    Tip(Number("service", "Shock factor", "", 1.25, 1.0, 5.0), "1 for an even load, 1.5 for a rough one, 2 for shocks"), Choice("quality", "Teeth are", {"Cut", "Ground"}),
                    Tip(Number("root", "Allowed bending stress", "MPa", 200.0, 0.1), "About 200 MPa for tempered steel and 350 MPa for hardened steel"),
                    Tip(Number("flank", "Allowed contact stress", "MPa", 650.0, 0.1), "About 650 MPa for tempered steel and 1400 MPa for hardened steel"), Number("wanted", "Wanted safety of the roots", "", 1.5, 1.0, 100.0)},
                   Gears});
    all.push_back({"bearing", "Bearing Life", "How long a ball or roller bearing lasts, after ISO 281.",
                   "  L10 = (C / P)^3 for balls, (C / P)^(10/3) for rollers, in million turns\n  P = 0.56 Fr + Y Fa when Fa / Fr > e, otherwise Fr\n  P0 = 0.6 Fr + 0.5 Fa, at least Fr",
                   {Choice("kind", "Bearing", {"Deep groove ball bearing", "Cylindrical roller bearing"}),
                    Number("dynamic", "Dynamic rating C", "kN", 14.0, 1.0e-6), Number("static", "Static rating C0", "kN", 6.95, 1.0e-6), Number("radial", "Force across the shaft", "N", 1000.0),
                    Number("axial", "Force along the shaft", "N", 0.0), Number("speed", "Speed", "rpm", 1500.0, 1.0e-3), Number("hours", "Wanted life", "h", 20000.0, 1.0),
                    Choice("reliability", "Bearings that last so long", {"90 %", "95 %", "96 %", "97 %", "98 %", "99 %"})},
                   Bearing});
    all.push_back({"belt", "Belt Drive", "The tension in a flat belt or V-belts and the force on the shafts.",
                   "  Tight / slack = exp(friction wrap), for a V-belt with friction / sin(groove / 2)\n  Pull = P / v, tension from the speed = mass v^2",
                   {Choice("kind", "Belt", {"Flat", "V-belt"}, 1), Number("power", "Power", "kW", 3.0, 1.0e-9), Number("speed", "Speed, first pulley", "rpm", 1450.0, 1.0e-3),
                    Number("diameter", "Diameter, first pulley", "mm", 100.0, kLeastLength), Number("diameter2", "Diameter, second pulley", "mm", 200.0, kLeastLength), Number("distance", "Between the axes", "mm", 400.0, kLeastLength),
                    Number("friction", "Friction", "", 0.3, 0.01, 2.0), When(Number("groove", "Angle of the groove", "\u00B0", 38.0, 20.0, 60.0), "kind", {1}),
                    Tip(Number("mass", "Mass of the belts per length", "kg/m", 0.12, 0.0, 100.0), "All belts together"), Number("service", "Shock factor", "", 1.2, 1.0, 5.0)},
                   Belt});
    const auto& chains = generators::DriveSizes(generators::DriveKind::Chain);
    const auto usual = std::find(chains.begin(), chains.end(), "08B");
    all.push_back({"chain", "Roller Chain", "The pull in a roller chain and how far it is from breaking.",
                   "  v = z p n, pull = P / v, tension from the speed = mass v^2\n  Safety = breaking load / (pull Ka + tension from the speed)",
                   {Choice("size", "Chain", chains, usual == chains.end() ? 0 : static_cast<int>(usual - chains.begin())), Number("strands", "Strands", "", 1.0, 1.0, 3.0),
                    Number("power", "Power", "kW", 1.0, 1.0e-9), Number("speed", "Speed, first sprocket", "rpm", 300.0, 1.0e-3), Number("teeth", "Teeth, first sprocket", "", 19.0, 9.0, 150.0),
                    Number("teeth2", "Teeth, second sprocket", "", 38.0, 9.0, 150.0), Number("distance", "Between the axes", "mm", 500.0, kLeastLength),
                    Number("mass", "Mass of the chain per length", "kg/m", 0.7, 0.0, 200.0), Number("service", "Shock factor", "", 1.25, 1.0, 5.0), Wanted(7.0)},
                   Chain});
    all.push_back({"clutch", "Disc Clutch or Brake", "The torque of a disc clutch or brake, and how fast it starts or stops something.",
                   "  Even wear: T = n friction F (ro + ri) / 2, p = F / (2 pi ri (ro - ri))\n  Time = J omega / (T - load), heat = T omega time / 2",
                   {Number("inner", "Inner diameter of the lining", "mm", 100.0, kLeastLength), Number("outer", "Outer diameter of the lining", "mm", 180.0, kLeastLength), Number("force", "Force that presses it", "N", 2000.0, 1.0e-6),
                    Tip(Number("faces", "Faces that rub", "", 2.0, 1.0, 100.0), "A disc between two plates has two"), Number("friction", "Friction", "", 0.3, 0.001, 2.0), Number("load", "Torque of the load", "N m", 20.0),
                    Number("inertia", "Moment of inertia", "kg m\u00B2", 0.5, 0.0), Number("speed", "Difference in speed", "rpm", 1500.0), Number("allowed", "Allowed pressure", "MPa", 0.5, 1.0e-6)},
                   Clutch});
    return all;
}

} // namespace spark3d::calculators
