// Beams, columns, plates, pressure vessels and shafts.
#include "calculator_parts.hpp"

#include <algorithm>
#include <array>
#include <iterator>
#include <span>

namespace spark3d::calculators {

namespace {

struct Section {
    double area = 0.0;
    double inertia = 0.0; // About the axis that it bends around
    double weakest = 0.0; // The smallest inertia of all directions
    double modulus = 0.0;
};

void AddSection(std::vector<Input>& inputs) {
    inputs.push_back(Choice("section", "Section", {"Rectangle", "Round bar", "Round tube", "Rectangular tube", "Own values"}));
    inputs.push_back(When(Number("width", "Width", "mm", 40.0, kLeastLength), "section", {0, 3}));
    inputs.push_back(When(Number("height", "Height, along the load", "mm", 60.0, kLeastLength), "section", {0, 3}));
    inputs.push_back(When(Number("diameter", "Outer diameter", "mm", 50.0, kLeastLength, 1.0e9, Source::FaceDiameter), "section", {1, 2}));
    inputs.push_back(When(Number("wall", "Wall thickness", "mm", 4.0, kLeastLength), "section", {2, 3}));
    inputs.push_back(When(Number("area", "Area", "mm\u00B2", 2400.0, 1.0e-6), "section", {4}));
    inputs.push_back(When(Number("inertia", "Second moment of area", "mm\u2074", 720000.0, 1.0e-9, 1.0e15), "section", {4}));
    inputs.push_back(When(Number("modulus", "Section modulus", "mm\u00B3", 24000.0, 1.0e-9, 1.0e13), "section", {4}));
}

kernel::Result<Section> SectionOf(const In& in) {
    using Found = kernel::Result<Section>;
    const auto box = [](double b, double h) { return std::array{b * h, b * h * h * h / 12.0, h * b * b * b / 12.0}; };
    Section s;
    double height = 0.0;
    switch (in.Whole("section")) {
    case 0:
    case 3: {
        const double b = in["width"];
        height = in["height"];
        auto outer = box(b, height);
        if (in.Whole("section") == 3) {
            const double t = in["wall"];
            if (2.0 * t >= std::min(b, height)) {
                return Found::Failure("The walls are too thick for the section");
            }
            const auto inner = box(b - 2.0 * t, height - 2.0 * t);
            for (std::size_t i = 0; i < outer.size(); ++i) {
                outer[i] -= inner[i];
            }
        }
        s = {outer[0], outer[1], std::min(outer[1], outer[2]), 0.0};
        break;
    }
    case 1:
    case 2: {
        height = in["diameter"];
        const double inner = in.Whole("section") == 2 ? height - 2.0 * in["wall"] : 0.0;
        if (inner < 0.0) {
            return Found::Failure("The walls are too thick for the section");
        }
        s.area = 0.25 * kPi * (height * height - inner * inner);
        s.inertia = s.weakest = kPi / 64.0 * (std::pow(height, 4.0) - std::pow(inner, 4.0));
        break;
    }
    default: s = {in["area"], in["inertia"], in["inertia"], in["modulus"]};
    }
    if (height > 0.0) {
        s.modulus = 2.0 * s.inertia / height;
    }
    return Found::Success(s);
}

Outcome Beam(const Values& values) {
    const In in(values);
    const auto section = SectionOf(in);
    if (!section) {
        return Outcome::Failure(section.error);
    }
    const double L = in["length"];
    const double EI = in["elasticity"] * section.value.inertia;
    const bool uniform = in.Whole("load") == 1;
    const double F = uniform ? in["line"] * L : in["force"]; // The whole load
    double moment = 0.0;
    double shear = 0.0;
    double sag = 0.0;
    switch (in.Whole("ends")) {
    case 0: // Rests on both ends
        moment = uniform ? F * L / 8.0 : F * L / 4.0;
        shear = 0.5 * F;
        sag = (uniform ? 5.0 / 384.0 : 1.0 / 48.0) * F * L * L * L / EI;
        break;
    case 1: // Held at one end
        moment = uniform ? F * L / 2.0 : F * L;
        shear = F;
        sag = (uniform ? 1.0 / 8.0 : 1.0 / 3.0) * F * L * L * L / EI;
        break;
    default: // Held at both ends
        moment = uniform ? F * L / 12.0 : F * L / 8.0;
        shear = 0.5 * F;
        sag = (uniform ? 1.0 / 384.0 : 1.0 / 192.0) * F * L * L * L / EI;
    }
    const double stress = moment / section.value.modulus;
    Answer a;
    a.outputs = {Out("Largest bending moment", moment / 1000.0, "N m"),
                 Out("Largest force at a support", shear, "N"),
                 Out("Section modulus", section.value.modulus, "mm\u00B3"),
                 Out("Bending stress", stress, "MPa"),
                 Out("Average shear stress", shear / section.value.area, "MPa"),
                 Out("Deflection", sag, "mm"),
                 Safety("Safety against yielding", in["yield"] / stress, in["wanted"])};
    if (sag > L / 250.0) {
        a.notes.push_back("The beam bends by more than 1/250 of its length, which many standards do not allow.");
    }
    if (sag > L / 10.0) {
        a.notes.push_back("The formulas are for small deflections. This one is too large for them.");
    }
    return Outcome::Success(std::move(a));
}

Outcome Column(const Values& values) {
    const In in(values);
    const auto section = SectionOf(in);
    if (!section) {
        return Outcome::Failure(section.error);
    }
    constexpr std::array kFactors{1.0, 2.0, 0.7, 0.5};
    const double effective = kFactors[static_cast<std::size_t>(in.Whole("ends"))] * in["length"];
    const double radius = std::sqrt(section.value.weakest / section.value.area);
    const double slenderness = effective / radius;
    const double E = in["elasticity"];
    const double yield = in["yield"];
    const double change = std::sqrt(2.0 * kPi * kPi * E / yield);
    const bool isEuler = slenderness > change;
    const double critical = isEuler ? kPi * kPi * E / (slenderness * slenderness)
                                    : yield * (1.0 - yield * slenderness * slenderness / (4.0 * kPi * kPi * E));
    const double load = critical * section.value.area;
    Answer a;
    a.outputs = {Out("Slenderness", slenderness), Out("Stress when it buckles", critical, "MPa"), Out("Load when it buckles", load / 1000.0, "kN"),
                 Out("Stress from the load", in["force"] / section.value.area, "MPa"),
                 Safety("Safety against buckling", load / in["force"], in["wanted"])};
    a.notes.push_back(isEuler ? "The column is slender, so the formula of Euler counts."
                              : "The column is short, so the formula of Johnson counts, which includes yielding.");
    return Outcome::Success(std::move(a));
}

/// Between the rows of a table, by the first column.
double Between(std::span<const std::array<double, 3>> table, double x, std::size_t column) {
    if (x >= table.back()[0]) {
        return table.back()[column];
    }
    const auto above = std::find_if(table.begin(), table.end(), [&](const auto& row) { return row[0] > x; });
    if (above == table.begin()) {
        return table.front()[column];
    }
    const auto& a = *std::prev(above);
    const auto& b = *above;
    return std::lerp(a[column], b[column], (x - a[0]) / (b[0] - a[0]));
}

Outcome Plate(const Values& values) {
    // Length by width, factor of the stress and of the deflection. For a very long plate the last row counts.
    static constexpr std::array<std::array<double, 3>, 10> kResting{{{1.0, 0.2874, 0.0444}, {1.2, 0.3762, 0.0616}, {1.4, 0.4530, 0.0770}, {1.6, 0.5172, 0.0906}, {1.8, 0.5688, 0.1017}, {2.0, 0.6102, 0.1110}, {3.0, 0.7134, 0.1335}, {4.0, 0.7410, 0.1400}, {5.0, 0.7476, 0.1417}, {10.0, 0.7500, 0.1421}}};
    static constexpr std::array<std::array<double, 3>, 7> kHeld{{{1.0, 0.3078, 0.0138}, {1.2, 0.3834, 0.0188}, {1.4, 0.4356, 0.0226}, {1.6, 0.4680, 0.0251}, {1.8, 0.4872, 0.0267}, {2.0, 0.4974, 0.0277}, {4.0, 0.5000, 0.0284}}};
    const In in(values);
    const double t = in["thickness"];
    const double q = in["pressure"];
    const double E = in["elasticity"];
    const bool held = in.Whole("edges") == 1;
    double stress = 0.0;
    double sag = 0.0;
    double across = 0.0;
    if (in.Whole("shape") == 0) {
        across = in["diameter"];
        const double r = 0.5 * across;
        const double D = E * t * t * t / (12.0 * (1.0 - kPoisson * kPoisson));
        stress = (held ? 0.75 : 0.375 * (3.0 + kPoisson)) * q * r * r / (t * t);
        sag = (held ? 1.0 : (5.0 + kPoisson) / (1.0 + kPoisson)) * q * std::pow(r, 4.0) / (64.0 * D);
    } else {
        across = std::min(in["width"], in["length"]);
        const double ratio = std::max(in["width"], in["length"]) / across;
        const std::span<const std::array<double, 3>> table = held ? std::span<const std::array<double, 3>>(kHeld) : std::span<const std::array<double, 3>>(kResting);
        stress = Between(table, ratio, 1) * q * across * across / (t * t);
        sag = Between(table, ratio, 2) * q * std::pow(across, 4.0) / (E * t * t * t);
    }
    Answer a;
    a.outputs = {Out("Largest stress", stress, "MPa"), Out("Deflection in the middle", sag, "mm"),
                 Safety("Safety against yielding", in["yield"] / stress, in["wanted"])};
    if (sag > 0.5 * t) {
        a.notes.push_back("The plate bends by more than half its thickness. It is then stiffer than these formulas say, so they are on the safe side.");
    }
    if (t > 0.25 * across) {
        a.notes.push_back("The plate is too thick for the formulas of thin plates.");
    }
    return Outcome::Success(std::move(a));
}

Outcome Vessel(const Values& values) {
    const In in(values);
    const double ri = 0.5 * in["diameter"];
    const double t = in["thickness"];
    const double ro = ri + t;
    const double p = in["pressure"];
    const bool closed = in.Whole("ends") == 0;
    const double around = p * (ro * ro + ri * ri) / (ro * ro - ri * ri); // At the inside, where it is largest
    const double along = closed ? p * ri * ri / (ro * ro - ri * ri) : 0.0;
    const double mises = std::sqrt(0.5 * (std::pow(around - along, 2.0) + std::pow(along + p, 2.0) + std::pow(around + p, 2.0)));
    Answer a;
    a.outputs = {Out("Stress around, at the inside", around, "MPa"), Out("Stress along the axis", along, "MPa"),
                 Out("Combined stress (von Mises)", mises, "MPa"),
                 Out("Growth of the inner diameter", 2.0 * ri / in["elasticity"] * (around + kPoisson * p - kPoisson * along), "mm"),
                 Safety("Safety against yielding", in["yield"] / mises, in["wanted"])};
    a.notes.push_back("Welds, openings and flat ends weaken a vessel. Pressure vessels need a check after the rules of your country.");
    return Outcome::Success(std::move(a));
}

Outcome Shaft(const Values& values) {
    const In in(values);
    const double d = in["diameter"];
    const double bore = in["bore"];
    if (bore >= d) {
        return Outcome::Failure("The bore must be smaller than the shaft");
    }
    const double L = in["length"];
    const double at = in["at"];
    const bool between = in.Whole("supports") == 0;
    if (between && at >= L) {
        return Outcome::Failure("The load must be between the bearings");
    }
    const double F = in["force"];
    const double torque = in["torque"] * 1000.0;
    const double E = in["elasticity"];
    const double inertia = kPi / 64.0 * (std::pow(d, 4.0) - std::pow(bore, 4.0));
    const double rest = L - at;
    // Beside the bearings, the load is `at` beyond the second one.
    const double moment = between ? F * at * rest / L : F * at;
    const double sag = between ? F * at * at * rest * rest / (3.0 * E * inertia * L) : F * at * at * (L + at) / (3.0 * E * inertia);
    const double bending = 0.5 * moment * d / inertia;
    const double twisting = 0.25 * torque * d / inertia;
    const double amplitude = in["notch"] * bending;
    const double mises = std::sqrt(amplitude * amplitude + 3.0 * twisting * twisting);
    const double G = E / (2.0 * (1.0 + kPoisson));
    Answer a;
    a.outputs = {Out("Largest bending moment", moment / 1000.0, "N m"), Out("Bending stress", bending, "MPa"), Out("Torsion stress", twisting, "MPa"),
                 Out("Combined stress (von Mises)", mises, "MPa"),
                 Safety("Safety against yielding", in["yield"] / std::sqrt(bending * bending + 3.0 * twisting * twisting), in["wanted"]),
                 // Goodman with the steady torsion of a shaft that turns under a load that stands still
                 Safety("Safety against fatigue", 1.0 / (amplitude / in["endurance"] + std::sqrt(3.0) * twisting / in["tensile"]), in["wanted"]),
                 Out("Deflection at the load", sag, "mm"), Out("Twist over the length", torque * L / (G * 2.0 * inertia) * 180.0 / kPi, "\u00B0")};
    if (sag > 0.0) {
        a.outputs.push_back(Out("Critical speed, if the load is a weight", 30.0 / kPi * std::sqrt(9806.65 / sag), "rpm"));
    }
    return Outcome::Success(std::move(a));
}

} // namespace

std::vector<Calculator> LoadCalculators() {
    std::vector<Calculator> all;

    Calculator beam{"beam", "Beam", "Stress and deflection of a straight beam under a load across it.",
                    "  Bending stress = M / W\n  Rests on both ends: M = F L / 4, f = F L^3 / (48 E I)\n"
                    "  Held at one end: M = F L, f = F L^3 / (3 E I)\n  Held at both ends: M = F L / 8, f = F L^3 / (192 E I)\n"
                    "  Even load q L: M = q L^2 / 8, / 2 or / 12, f = 5 q L^4 / (384 E I), q L^4 / (8 E I) or q L^4 / (384 E I)",
                    {}, Beam};
    beam.inputs = {Choice("ends", "Supports", {"Rests on both ends", "Held at one end", "Held at both ends"}),
                   Choice("load", "Load", {"One force, in the middle or at the free end", "Spread evenly"}),
                   When(Number("force", "Force", "N", 1000.0, 1.0e-6), "load", {0}),
                   When(Number("line", "Load per length", "N/mm", 1.0, 1.0e-9), "load", {1}),
                   Number("length", "Length", "mm", 1000.0, kLeastLength)};
    AddSection(beam.inputs);
    beam.inputs.insert(beam.inputs.end(), {Yield(), Elasticity(), Wanted()});
    all.push_back(std::move(beam));

    Calculator column{"column", "Column", "The load at which a long bar under pressure buckles.",
                      "  Slenderness = K L / sqrt(I / A), with K = 1, 2, 0.7 or 0.5\n"
                      "  Euler: stress = pi^2 E / slenderness^2\n"
                      "  Johnson, for short ones: stress = Re (1 - Re slenderness^2 / (4 pi^2 E))",
                      {}, Column};
    column.inputs = {Choice("ends", "Ends", {"Both can turn", "One held, the other free", "One held, the other can turn", "Both held"}),
                     Number("force", "Load", "N", 10000.0, 1.0e-6), Number("length", "Length", "mm", 1000.0, kLeastLength)};
    AddSection(column.inputs);
    column.inputs.insert(column.inputs.end(), {Yield(), Elasticity(), Wanted(3.0)});
    all.push_back(std::move(column));

    all.push_back({"plate", "Plate", "Stress and deflection of a flat plate under an even pressure.",
                   "  Round, held: stress = 0.75 p r^2 / t^2, f = p r^4 / (64 D)\n"
                   "  Round, resting: stress = 3 (3 + v) p r^2 / (8 t^2), f = (5 + v) p r^4 / (64 (1 + v) D)\n"
                   "  D = E t^3 / (12 (1 - v^2)), v = 0.3\n"
                   "  Rectangular: stress = b p w^2 / t^2, f = a p w^4 / (E t^3), a and b from the tables of Roark",
                   {Choice("shape", "Shape", {"Round", "Rectangular"}), Choice("edges", "Edges", {"Rest on a support", "Held all around"}),
                    When(Number("diameter", "Diameter", "mm", 200.0, kLeastLength), "shape", {0}),
                    When(Number("width", "Width", "mm", 200.0, kLeastLength), "shape", {1}),
                    When(Number("length", "Length", "mm", 300.0, kLeastLength), "shape", {1}),
                    Number("thickness", "Thickness", "mm", 5.0, kLeastLength), Number("pressure", "Pressure", "MPa", 0.1, 1.0e-9),
                    Yield(), Elasticity(), Wanted()},
                   Plate});

    all.push_back({"vessel", "Pressure in a Cylinder", "Stress in the wall of a pipe or cylinder with pressure inside.",
                   "  Formulas of Lam\u00E9, at the inside:\n  around = p (ro^2 + ri^2) / (ro^2 - ri^2)\n  along = p ri^2 / (ro^2 - ri^2)",
                   {Choice("ends", "Ends", {"Closed", "Open"}), Number("diameter", "Inner diameter", "mm", 100.0, kLeastLength, 1.0e9, Source::FaceDiameter),
                    Number("thickness", "Wall thickness", "mm", 5.0, kLeastLength), Number("pressure", "Pressure inside", "MPa", 1.0, 1.0e-9),
                    Yield(), Elasticity(), Wanted(2.0)},
                   Vessel});

    all.push_back({"shaft", "Shaft", "Bending, torsion, fatigue and deflection of a shaft that turns.",
                   "  Bending = 32 M d / (pi (d^4 - b^4)), torsion = 16 T d / (pi (d^4 - b^4))\n"
                   "  Combined = sqrt(bending^2 + 3 torsion^2)\n"
                   "  Fatigue (Goodman): 1 / S = notch bending / endurance + sqrt(3) torsion / Rm\n"
                   "  Critical speed = sqrt(g / f)",
                   {Choice("supports", "Load", {"Between the bearings", "Beside the bearings"}),
                    Number("diameter", "Shaft diameter", "mm", 30.0, kLeastLength, 1.0e9, Source::FaceDiameter), Number("bore", "Bore", "mm", 0.0),
                    Number("length", "Between the bearings", "mm", 300.0, kLeastLength),
                    Number("at", "Load from the nearer bearing", "mm", 150.0, kLeastLength), Number("force", "Force across the shaft", "N", 1000.0),
                    Number("torque", "Torque", "N m", 50.0),
                    Tip(Number("notch", "Notch factor", "", 1.8, 1.0, 10.0), "How much a shoulder, groove or keyway raises the stress. About 1.5 to 3"),
                    Tip(Number("endurance", "Endurance limit", "MPa", 180.0, 0.1), "The bending stress that the shaft survives forever. For steel about 0.3 to 0.5 of the tensile strength, less for a rough or large shaft"),
                    Number("tensile", "Tensile strength", "MPa", 500.0, 0.1, 1.0e5, Source::Tensile), Yield(), Elasticity(), Wanted()},
                   Shaft});
    return all;
}

} // namespace spark3d::calculators
