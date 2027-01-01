#include "spark3d/rocketry/aerodynamics.hpp"

#include "fin_geometry.hpp"
#include "rail_buttons.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

// The formulas and tables in this file follow OpenRocket 24.12, Copyright (C) 2007-2025 Sampo
// Niskanen and others, GPL-3.0-or-later: BarrowmanCalculator, SymmetricComponentCalc, FinSetCalc
// and TubeCalc. They were rewritten in C++ for SPARK3D.

namespace spark3d::rocketry {

namespace {

constexpr double kPi = std::numbers::pi;
constexpr double kGamma = 1.4;
constexpr double kStallAngle = 20.0 * kPi / 180.0;
/// Galejs' factor for the lift of a tilted body.
constexpr double kBodyLift = 1.1;
constexpr double kFinSubsonic = 0.9;
constexpr double kFinSupersonic = 1.5;

double Square(double v) { return v * v; }

/// A blend between two regions, at Mach 0.9 and 1.1.
double AcrossMachOne(double mach, double below, double above) {
    if (mach <= 0.9) {
        return below;
    }
    if (mach >= 1.1) {
        return above;
    }
    return above * (mach - 0.9) / 0.2 + below * (1.1 - mach) / 0.2;
}

double StagnationDrag(double mach) {
    const double m2 = mach * mach;
    const double pressure = mach <= 1.0
                                ? 1.0 + m2 / 4.0 + m2 * m2 / 40.0
                                : 1.84 - 0.76 / m2 + 0.166 / (m2 * m2) + 0.035 / (m2 * m2 * m2);
    return 0.85 * pressure;
}

double BaseDrag(double mach) { return mach <= 1.0 ? 0.12 + 0.13 * mach * mach : 0.25 / mach; }

/// Skin friction of a painted surface, turbulent from the start.
double FrictionCoefficient(double mach, double reynolds, double relativeRoughness) {
    const double smooth = reynolds < 1e4 ? 1.48e-2 : 1.0 / Square(1.5 * std::log(reynolds) - 5.6);
    const double below = 1.0 - 0.1 * mach * mach;
    const double smoothFactor = AcrossMachOne(mach, below, std::pow(1.0 + 0.15 * mach * mach, -0.58));
    const double at = std::clamp(mach, 0.9, 1.1);
    const double roughFactor =
        mach < 0.9   ? below
        : mach > 1.1 ? 1.0 / (1.0 + 0.18 * mach * mach)
                     : AcrossMachOne(at, 1.0 - 0.1 * 0.81, 1.0 / (1.0 + 0.18 * 1.21));
    return std::max(smooth * smoothFactor, 0.032 * std::pow(relativeRoughness, 0.2) * roughFactor);
}

/// The cubic with the given values and slopes at both ends.
double Hermite(double x, double a, double b, double va, double vb, double da, double db) {
    const double h = b - a;
    const double t = (x - a) / h;
    return va * (1.0 + 2.0 * t) * Square(1.0 - t) + h * da * t * Square(1.0 - t)
           + vb * t * t * (3.0 - 2.0 * t) + h * db * t * t * (t - 1.0);
}

/// Pressure drag of a cone or ogive above the speed of sound.
double OgiveDrag(double mach, double parameter, double sine) {
    const double shape = 0.72 * Square(parameter - 0.5) + 0.82;
    if (mach >= 1.3) {
        return shape * (2.1 * sine * sine + 0.5 * sine / std::sqrt(mach * mach - 1.0));
    }
    return shape
           * Hermite(mach, 1.0, 1.3, sine, 2.1 * sine * sine + 0.6019 * sine,
                     4.0 / (kGamma + 1.0) * (1.0 - 0.5 * sine), -1.1341 * sine);
}

// Measured pressure drag of noses three diameters long, from NASA TR R-100, page 16.
struct Measured {
    double mach;
    double drag;
};
constexpr std::array<Measured, 7> kEllipsoid{
    {{1.2, 0.110}, {1.25, 0.128}, {1.3, 0.140}, {1.4, 0.148}, {1.6, 0.152}, {2.0, 0.159}, {2.4, 0.162}}};
constexpr std::array<Measured, 9> kPower14{{{1.2, 0.140}, {1.3, 0.156}, {1.4, 0.169}, {1.6, 0.192}, {1.8, 0.206},
                                            {2.2, 0.227}, {2.6, 0.241}, {3.0, 0.249}, {3.6, 0.252}}};
constexpr std::array<Measured, 9> kPower12{{{0.925, 0.0}, {0.95, 0.014}, {1.0, 0.050}, {1.05, 0.060}, {1.1, 0.059},
                                            {1.2, 0.081}, {1.3, 0.084}, {1.7, 0.085}, {2.0, 0.078}}};
constexpr std::array<Measured, 10> kPower34{{{0.8, 0.0}, {0.9, 0.015}, {1.0, 0.078}, {1.06, 0.121}, {1.2, 0.110},
                                             {1.4, 0.098}, {1.6, 0.090}, {2.0, 0.084}, {2.8, 0.078}, {3.4, 0.074}}};
constexpr std::array<Measured, 10> kVonKarman{{{0.9, 0.0}, {0.95, 0.010}, {1.0, 0.027}, {1.05, 0.055}, {1.1, 0.070},
                                               {1.2, 0.081}, {1.4, 0.095}, {1.6, 0.097}, {2.0, 0.091}, {3.0, 0.083}}};
constexpr std::array<Measured, 9> kLvHaack{{{0.9, 0.0}, {0.95, 0.010}, {1.0, 0.024}, {1.05, 0.066}, {1.1, 0.084},
                                            {1.2, 0.100}, {1.4, 0.114}, {1.6, 0.117}, {2.0, 0.113}}};
constexpr std::array<Measured, 8> kParabolic{{{0.95, 0.0}, {0.975, 0.016}, {1.0, 0.041}, {1.05, 0.092},
                                              {1.1, 0.109}, {1.2, 0.119}, {1.4, 0.113}, {1.7, 0.108}}};
constexpr std::array<Measured, 9> kParabolic12{{{0.8, 0.0}, {0.9, 0.016}, {0.95, 0.042}, {1.0, 0.100}, {1.05, 0.126},
                                                {1.1, 0.125}, {1.3, 0.100}, {1.5, 0.090}, {1.8, 0.088}}};
constexpr std::array<Measured, 8> kParabolic34{{{0.9, 0.0}, {0.95, 0.023}, {1.0, 0.073}, {1.05, 0.098},
                                                {1.1, 0.107}, {1.2, 0.106}, {1.4, 0.089}, {1.7, 0.082}}};

} // namespace

double RocketAerodynamics::Interpolate(const std::vector<Point>& table, double mach) {
    if (table.empty()) {
        return 0.0;
    }
    if (mach <= table.front().mach) {
        return table.front().value;
    }
    const auto after = std::upper_bound(table.begin(), table.end(), mach,
                                        [](double m, const Point& p) { return m < p.mach; });
    if (after == table.end()) {
        return table.back().value;
    }
    const auto before = after - 1;
    return before->value
           + (after->value - before->value) * (mach - before->mach) / (after->mach - before->mach);
}

std::vector<RocketAerodynamics::Point> RocketAerodynamics::WithLowSpeeds(std::vector<Point> table, double sine) {
    // Below the table: a power curve that meets it with the same slope.
    const Point first = table.front();
    if (first.value < 0.001) {
        return table;
    }
    const double atRest = 0.8 * sine * sine;
    const double slope = (Interpolate(table, first.mach + 0.01) - first.value) / 0.01;
    if (atRest >= first.value - 0.01 || slope <= 0.01) {
        return table;
    }
    const double power = first.mach * slope / (first.value - atRest);
    const double factor = (first.value - atRest) / std::pow(first.mach, power);
    std::vector<Point> below;
    for (int i = 0; 0.05 * i < first.mach - 1e-9; ++i) {
        below.push_back({0.05 * i, factor * std::pow(0.05 * i, power) + atRest});
    }
    table.insert(table.begin(), below.begin(), below.end());
    return table;
}

std::vector<RocketAerodynamics::Point> RocketAerodynamics::NoseDragTable(const BodySection& section) {
    const double width = section.aftRadius - section.foreRadius;
    const double fineness = section.length / (2.0 * width);
    const double rise = section.aftRadius - section.RadiusAt(0.99 * section.length);
    const double sine = rise / std::hypot(rise, 0.01 * section.length);
    const double coneSine = 1.0 / std::sqrt(1.0 + 4.0 * fineness * fineness);
    const double p = section.shapeParameter;

    using Table = std::vector<Point>;
    const auto measured = [](const auto& values) {
        Table table;
        for (const Measured& m : values) {
            table.push_back({m.mach, m.drag});
        }
        return table;
    };
    const auto ogive = [](double parameter, double angle) {
        Table table;
        for (int i = 0; i <= 150; ++i) {
            const double mach = 1.0 + 0.02 * i;
            table.push_back({mach, OgiveDrag(mach, parameter, angle)});
        }
        return table;
    };
    const auto blunt = [] {
        Table table;
        for (int i = 0; i < 60; ++i) {
            table.push_back({0.05 * i, StagnationDrag(0.05 * i)});
        }
        return table;
    };
    const auto mix = [](const Table& a, const Table& b, double share) {
        std::vector<double> machs;
        for (const Table* t : {&a, &b}) {
            for (const Point& point : *t) {
                machs.push_back(point.mach);
            }
        }
        std::sort(machs.begin(), machs.end());
        machs.erase(std::unique(machs.begin(), machs.end()), machs.end());
        Table table;
        for (const double m : machs) {
            table.push_back({m, (1.0 - share) * Interpolate(a, m) + share * Interpolate(b, m)});
        }
        return table;
    };

    Table table;
    bool forFinenessThree = true;
    switch (section.shape) {
    case NoseShape::Conical:
        table = ogive(0.0, sine);
        forFinenessThree = false;
        break;
    case NoseShape::Ogive:
        table = ogive(p, sine);
        forFinenessThree = false;
        break;
    case NoseShape::Ellipsoid:
        table = measured(kEllipsoid);
        break;
    case NoseShape::PowerSeries:
        table = p <= 0.25   ? mix(blunt(), measured(kPower14), p * 4.0)
                : p <= 0.5  ? mix(measured(kPower14), measured(kPower12), (p - 0.25) * 4.0)
                : p <= 0.75 ? mix(measured(kPower12), measured(kPower34), (p - 0.5) * 4.0)
                            : mix(measured(kPower34), ogive(0.0, coneSine), (p - 0.75) * 4.0);
        break;
    case NoseShape::ParabolicSeries:
        table = p <= 0.5    ? mix(ogive(0.0, coneSine), measured(kParabolic12), p * 2.0)
                : p <= 0.75 ? mix(measured(kParabolic12), measured(kParabolic34), (p - 0.5) * 4.0)
                            : mix(measured(kParabolic34), measured(kParabolic), (p - 0.75) * 4.0);
        break;
    case NoseShape::HaackSeries:
        table = mix(measured(kVonKarman), measured(kLvHaack), p * 3.0);
        break;
    }
    if (forFinenessThree) {
        const double exponent = std::log(fineness + 1.0) / std::log(4.0);
        for (Point& point : table) {
            const double stagnation = StagnationDrag(std::min(point.mach, 2.95));
            point.value = stagnation * std::pow(point.value / stagnation, exponent);
        }
    }
    return WithLowSpeeds(std::move(table), sine);
}

RocketAerodynamics::RocketAerodynamics(const RocketDesign& design)
    : referenceArea_(kPi * Square(design.MaxRadius())),
      referenceDiameter_(2.0 * design.MaxRadius()),
      length_(design.Tail()),
      bodyLength_(design.Tail()),
      roughness_(design.surfaceRoughness) {
    AddBody(design, 0.0, 1, 0.0);
    for (const SideGroup& side : design.sides) {
        AddBody(side.design, side.position, side.count, side.turn);
    }
}

void RocketAerodynamics::AddSections(const RocketDesign& design, int copies, double& start, int kSlices) {
    for (const BodySection& s : design.body) {
        Section section;
        section.copies = copies;
        section.isFirst = &s == &design.body.front();
        section.start = start;
        section.length = s.length;
        section.foreRadius = s.foreRadius;
        section.aftRadius = s.aftRadius;
        const double dx = s.length / kSlices;
        double volume = 0.0;
        double moment = 0.0;
        for (int i = 0; i < kSlices; ++i) {
            const double r0 = s.RadiusAt(i * dx);
            const double r1 = s.RadiusAt((i + 1) * dx);
            volume += kPi / 3.0 * dx * (r0 * r0 + r0 * r1 + r1 * r1);
            section.wetArea += kPi * (r0 + r1) * std::hypot(dx, r1 - r0);
            section.planformArea += dx * (r0 + r1);
            moment += dx * (r0 + r1) * (i + 0.5) * dx;
        }
        section.planformCenter = start + moment / section.planformArea;
        if (s.foreRadius != s.aftRadius) {
            const double a0 = kPi * Square(s.foreRadius);
            const double a1 = kPi * Square(s.aftRadius);
            section.slope = 2.0 * (a1 - a0) / referenceArea_;
            section.center = start + (s.length * a1 - volume) / (a1 - a0);
        }
        if (s.aftRadius > s.foreRadius) {
            section.noseDrag = NoseDragTable(s);
        }
        sections_.push_back(std::move(section));
        start += s.length;
    }
}

void RocketAerodynamics::AddFins(const FinSet& f, int copies, double turn, double position, const RocketDesign& design, int kSlices) {
    Fins fins;
    fins.count = f.count;
    fins.copies = copies;
    for (int copy = 0; copy < copies; ++copy) {
        for (int i = 0; i < f.count; ++i) {
            const double angle = turn + 2.0 * kPi * copy / copies + f.turn + 2.0 * kPi * i / f.count;
            fins.alongX += std::cos(2.0 * angle) / fins.Total();
            fins.alongY += std::sin(2.0 * angle) / fins.Total();
        }
    }
    fins.position = position + f.position;
    fins.bodyRadius = design.RadiusAt(f.position + f.RootChord());
    fins.thickness = f.thickness;
    fins.crossSection = f.crossSection;
    fins.span = f.Span();
    const std::vector<FinStrip> strips = FinStrips(f.outline, kSlices);
    double middleSweep = 0.0;
    double leadSweep = 0.0;
    double outlineArea = 0.0; // With notches in the edges filled
    for (std::size_t i = 0; i < strips.size(); ++i) {
        const FinStrip& s = strips[i];
        const double area = s.chord * s.height;
        outlineArea += area;
        fins.area += s.solid * s.height;
        fins.meanChord += area * s.chord;
        fins.meanChordLead += area * s.lead;
        length_ = std::max(length_, fins.position + s.lead + s.chord);
        if (i > 0) {
            const FinStrip& last = strips[i - 1];
            const double dy = s.y - last.y;
            const double lead = s.lead - last.lead;
            const double middle = lead + (s.chord - last.chord) / 2.0;
            middleSweep += dy / std::hypot(middle, dy);
            leadSweep += dy / std::hypot(lead, dy);
        }
    }
    fins.meanChord /= outlineArea;
    fins.meanChordLead /= outlineArea;
    fins.cosMiddleSweep = middleSweep / static_cast<double>(strips.size() - 1);
    fins.cosLeadSweep = leadSweep / static_cast<double>(strips.size() - 1);
    fins.aspectRatio = 2.0 * Square(fins.span) / fins.area;

    // Fins side by side disturb each other from the fifth on.
    int neighbors = 0;
    for (const FinSet& other : design.fins) {
        if (&other == &f || (other.position < f.position + f.RootChord() - 0.005 && other.position + other.RootChord() > f.position + 0.005)) {
            neighbors += other.count;
        }
    }
    constexpr std::array<double, 4> kInterference{0.948, 0.913, 0.854, 0.81};
    if (neighbors > 8) {
        fins.interference = 0.75;
    } else if (neighbors > 4) {
        fins.interference = kInterference[static_cast<std::size_t>(neighbors - 5)];
    }
    fins_.push_back(fins);
}

void RocketAerodynamics::AddBody(const RocketDesign& design, double position, int copies, double turn) {
    constexpr int kSlices = 400;
    for (const LaunchLug& lug : design.lugs) {
        lugs_.push_back({lug, copies});
    }
    for (const RailButton& button : design.buttons) {
        buttons_.push_back({button, copies});
    }
    double start = position;
    AddSections(design, copies, start, kSlices);

    for (const FinSet& f : design.fins) {
        AddFins(f, copies, turn, position, design, kSlices);
    }
}

double RocketAerodynamics::FinSlope(const Fins& fins, double mach, double tilt) {
    const double sweptArea = fins.area * fins.cosMiddleSweep;
    const double ratio = Square(Square(fins.span) / sweptArea);
    const auto subsonic = [&](double m) {
        return 2.0 * kPi * Square(fins.span) / (1.0 + std::sqrt(1.0 + (1.0 - m * m) * ratio));
    };
    const auto supersonic = [&](double m) {
        const double beta = std::sqrt(m * m - 1.0);
        const double k1 = 2.0 / beta;
        const double k2 = ((kGamma + 1.0) * std::pow(m, 4) - 4.0 * beta * beta) / (4.0 * std::pow(beta, 4));
        const double k3 = ((kGamma + 1.0) * std::pow(m, 8)
                           + (2.0 * kGamma * kGamma - 7.0 * kGamma - 5.0) * std::pow(m, 6)
                           + 10.0 * (kGamma + 1.0) * std::pow(m, 4) + 8.0)
                          / (6.0 * std::pow(beta, 7));
        return fins.area * (k1 + k2 * tilt + k3 * tilt * tilt);
    };
    if (mach <= kFinSubsonic) {
        return subsonic(mach);
    }
    if (mach >= kFinSupersonic) {
        return supersonic(std::min(mach, 4.9));
    }
    // Between the two: matching values and slopes, and no curvature at the lower end.
    const double root = std::sqrt(1.0 + (1.0 - Square(kFinSubsonic)) * ratio);
    const double lowSlope = 2.0 * kPi * Square(fins.span) * kFinSubsonic * ratio
                            / (root * Square(1.0 + root));
    const double highSlope = -2.0 * fins.area * kFinSupersonic / std::pow(Square(kFinSupersonic) - 1.0, 1.5);
    const double low = subsonic(kFinSubsonic);
    const double high = supersonic(kFinSupersonic);
    const double h = kFinSupersonic - kFinSubsonic;
    const double curvature = (6.0 * (high - low) / h - 4.0 * lowSlope - 2.0 * highSlope) / h;
    return Hermite(mach, kFinSubsonic, kFinSupersonic, low, high, lowSlope, highSlope)
           - curvature / (2.0 * h * h) * Square(mach - kFinSubsonic) * Square(mach - kFinSupersonic);
}

double RocketAerodynamics::FinCenter(const Fins& fins, double mach) {
    const double ar = fins.aspectRatio;
    double share = 0.25;
    if (mach >= 2.0) {
        const double beta = std::sqrt(mach * mach - 1.0);
        share = (ar * beta - 0.67) / (2.0 * ar * beta - 1.0);
    } else if (mach > 0.5) {
        const double d = Square(1.0 - 3.4641 * ar);
        const std::array<double, 6> c{9.16049 * (-0.588838 + ar) * (-0.20624 + ar) / d,
                                      -31.6049 * (-0.705375 + ar) * (-0.198476 + ar) / d,
                                      55.3086 * (-0.711482 + ar) * (-0.196772 + ar) / d,
                                      -39.5062 * (-0.72074 + ar) * (-0.194245 + ar) / d,
                                      12.8395 * (-0.725688 + ar) * (-0.19292 + ar) / d,
                                      -1.58025 * (-0.728769 + ar) * (-0.192105 + ar) / d};
        share = 0.0;
        for (auto i = c.rbegin(); i != c.rend(); ++i) {
            share = share * mach + *i;
        }
    }
    return fins.position + fins.meanChordLead + share * fins.meanChord;
}

NormalForce RocketAerodynamics::Normal(double mach, double tilt) const {
    const double angle = std::min(std::abs(tilt), kPi - std::abs(tilt));
    const double sinc = angle < 1e-6 ? 1.0 : std::sin(angle) / angle;
    double slope = 0.0;
    double moment = 0.0;
    for (const Section& s : sections_) {
        slope += s.copies * s.slope * sinc;
        moment += s.copies * s.slope * sinc * s.center;
        const double lift = s.copies * kBodyLift * s.planformArea / referenceArea_ * std::sin(angle) * sinc;
        slope += lift;
        moment += lift * s.planformCenter;
    }
    // `share` is the part of the fins that stands across the wind.
    const auto forceOf = [&](const Fins& f, double share) {
        const double body = 1.0 + f.bodyRadius / (f.span + f.bodyRadius);
        const double one = FinSlope(f, mach, std::min(angle, kStallAngle)) / referenceArea_;
        // Fins stop lifting more once they stall.
        const double stall = angle > kStallAngle ? kStallAngle / angle : 1.0;
        return one * f.Total() * share * f.interference * body * stall;
    };
    struct Uneven {
        const Fins* fins;
        double slope; // When all of them stand across the wind
        double center;
    };
    std::vector<Uneven> uneven;
    for (const Fins& f : fins_) {
        if (f.IsEven()) {
            const double all = forceOf(f, 0.5);
            slope += all;
            moment += all * FinCenter(f, mach);
        } else {
            uneven.push_back({&f, forceOf(f, 1.0), FinCenter(f, mach)});
        }
    }
    // Fins such as a single pair help in one direction only. Take the wind direction that moves the
    // center of pressure the farthest to the front.
    if (!uneven.empty()) {
        constexpr int kDirections = 36;
        double worst = 0.0;
        double worstSlope = 0.0;
        double worstMoment = 0.0;
        for (int i = 0; i < kDirections; ++i) {
            const double twice = 2.0 * kPi * i / kDirections; // Fins look the same from both ends.
            double slopeHere = slope;
            double momentHere = moment;
            for (const Uneven& u : uneven) {
                const double share = 0.5 - 0.5 * (u.fins->alongX * std::cos(twice) + u.fins->alongY * std::sin(twice));
                slopeHere += share * u.slope;
                momentHere += share * u.slope * u.center;
            }
            const double center = slopeHere > 1e-9 ? momentHere / slopeHere : 0.0;
            if (i == 0 || center < worst) {
                worst = center;
                worstSlope = slopeHere;
                worstMoment = momentHere;
            }
        }
        slope = worstSlope;
        moment = worstMoment;
    }
    NormalForce result;
    result.slope = slope;
    result.centerOfPressure = std::abs(slope) > 1e-9 ? moment / slope : 0.0;
    return result;
}

std::vector<NormalForce> RocketAerodynamics::NormalParts(double mach) const {
    std::vector<NormalForce> parts;
    for (const Section& s : sections_) {
        parts.push_back({s.copies * s.slope, s.center});
    }
    for (const Fins& f : fins_) {
        const double body = 1.0 + f.bodyRadius / (f.span + f.bodyRadius);
        parts.push_back({FinSlope(f, mach, 0.0) / referenceArea_ * f.Total() * 0.5 * f.interference * body, FinCenter(f, mach)});
    }
    return parts;
}

double RocketAerodynamics::TurnDamping(double mach, double around) const {
    double damping = 0.0;
    for (const Section& s : sections_) {
        const double arm = s.center - around;
        damping += s.copies * s.slope * arm * arm;
    }
    for (const Fins& f : fins_) {
        const double body = 1.0 + f.bodyRadius / (f.span + f.bodyRadius);
        const double all = FinSlope(f, mach, 0.0) / referenceArea_ * f.Total() * f.LeastShare() * f.interference * body;
        const double arm = FinCenter(f, mach) - around;
        damping += all * arm * arm;
    }
    return std::max(damping, 0.0);
}

DragCoefficients RocketAerodynamics::Drag(double speed, const Air& air) const {
    const double v = std::max(std::abs(speed), 0.01);
    const double mach = v / air.soundSpeed;
    const double stagnation = StagnationDrag(mach);
    const double base = BaseDrag(mach);
    const double friction =
        FrictionCoefficient(mach, v * length_ / air.kinematicViscosity, roughness_ / length_);

    DragCoefficients drag;
    double bodyArea = 0.0;
    double lastRadius = 0.0;
    for (std::size_t i = 0; i < sections_.size(); ++i) {
        const Section& s = sections_[i];
        bodyArea += s.copies * s.wetArea;
        if (s.isFirst) {
            lastRadius = 0.0;
        }
        // A step out in the body meets the air head on.
        if (s.foreRadius > lastRadius) {
            drag.pressure += s.copies * stagnation * kPi * (Square(s.foreRadius) - Square(lastRadius));
        }
        const double front = s.copies * kPi * std::abs(Square(s.foreRadius) - Square(s.aftRadius));
        if (s.aftRadius > s.foreRadius) {
            drag.pressure += Interpolate(s.noseDrag, mach) * front;
        } else if (s.aftRadius < s.foreRadius) {
            const double fineness = s.length / (2.0 * (s.foreRadius - s.aftRadius));
            drag.pressure += base * front * std::clamp((3.0 - fineness) / 2.0, 0.0, 1.0);
        }
        const double nextRadius = i + 1 < sections_.size() && !sections_[i + 1].isFirst ? sections_[i + 1].foreRadius : 0.0;
        if (nextRadius < s.aftRadius) {
            drag.base += s.copies * base * kPi * (Square(s.aftRadius) - Square(nextRadius));
        }
        lastRadius = s.aftRadius;
    }
    const double slenderness = bodyLength_ / (referenceDiameter_ / 2.0);
    drag.friction = friction * bodyArea * (1.0 + 1.0 / (2.0 * slenderness));

    for (const Fins& f : fins_) {
        drag.friction += f.Total() * friction * (1.0 + 2.0 * f.thickness / f.meanChord) * 2.0 * f.area;
        double edge = stagnation;
        if (f.crossSection != FinCrossSection::Square) {
            edge = mach < 0.9   ? std::pow(1.0 - mach * mach, -0.417) - 1.0
                   : mach < 1.0 ? 1.0 - 1.785 * (mach - 0.9)
                                : 1.214 - 0.502 / Square(mach) + 0.1095 / std::pow(mach, 4);
        }
        edge *= Square(f.cosLeadSweep);
        if (f.crossSection == FinCrossSection::Square) {
            edge += base;
        } else if (f.crossSection == FinCrossSection::Rounded) {
            edge += base / 2.0;
        }
        drag.pressure += f.Total() * edge * f.span * f.thickness;
    }
    for (const auto& [l, copies] : lugs_) {
        const double inner = kPi * Square(l.innerRadius);
        const double front = kPi * Square(l.outerRadius) - inner;
        double inside = 0.0;
        if (l.innerRadius > 0.0) {
            // Flow through a pipe: Swamee-Jain friction and the Darcy-Weisbach pressure loss.
            const double d = 2.0 * l.innerRadius;
            const double reynolds = v * d / air.kinematicViscosity;
            const double f = 0.25
                             / Square(std::log10(roughness_ / (3.7 * d) + 5.74 / std::pow(reynolds, 0.9)));
            inside = f * l.length / d * inner;
        }
        drag.pressure += copies * (inside + 0.7 * (stagnation + base) * front);
    }
    for (const auto& [button, copies] : buttons_) {
        drag.pressure += copies * stagnation * ButtonDragArea(button, v, air);
    }
    drag.friction /= referenceArea_;
    drag.pressure /= referenceArea_;
    drag.base /= referenceArea_;
    return drag;
}

double StabilityMargin(const RocketAerodynamics& aerodynamics, double centerOfGravity, double mach) {
    return (aerodynamics.Normal(mach).centerOfPressure - centerOfGravity) / aerodynamics.ReferenceDiameter();
}

} // namespace spark3d::rocketry
