#include "spark3d/rocketry/mass_properties.hpp"

#include "fin_geometry.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spark3d::rocketry {

namespace {

constexpr int kSlices = 400;

MassProperties SectionMass(const BodySection& s, double start) {
    MassProperties total;
    const double dx = s.length / kSlices;
    for (int i = 0; i < kSlices; ++i) {
        const double x = (i + 0.5) * dx;
        const double outer = s.RadiusAt(x);
        // The wall is measured square to the surface, so a sloped wall is thicker across the axis.
        const double slope = (s.RadiusAt(x + dx / 2.0) - s.RadiusAt(x - dx / 2.0)) / dx;
        const double inner = std::max(outer - s.wallThickness * std::hypot(1.0, slope), 0.0);
        const double mass = s.density * std::numbers::pi * (outer * outer - inner * inner) * dx;
        total.Add(CylinderMass(mass, start + i * dx, dx, outer, inner));
    }
    return total;
}

/// The share of a square-edged plate that is left after shaping, as OpenRocket counts it.
double ShapedShare(FinCrossSection crossSection) {
    switch (crossSection) {
    case FinCrossSection::Square:
        break;
    case FinCrossSection::Rounded:
        return 0.99;
    case FinCrossSection::Airfoil:
        return 0.85;
    }
    return 1.0;
}

MassProperties FinSetMass(const RocketDesign& design, const FinSet& fins) {
    MassProperties total;
    const double bodyRadius = design.RadiusAt(fins.position + fins.RootChord());
    const double sheet = fins.count * fins.density * fins.thickness * ShapedShare(fins.crossSection);
    for (const FinStrip& strip : FinStrips(fins.outline, kSlices)) {
        MassProperties one;
        one.mass = sheet * strip.solid * strip.height;
        one.centerOfGravity = fins.position + strip.center;
        const double r = bodyRadius + strip.y;
        one.rollInertia = one.mass * r * r;
        one.pitchInertia = one.mass * (strip.spread + r * r / 2.0);
        total.Add(one);
    }
    return total;
}

} // namespace

void MassProperties::Add(const MassProperties& other) {
    const double sum = mass + other.mass;
    if (sum <= 0.0) {
        return;
    }
    const double center = (mass * centerOfGravity + other.mass * other.centerOfGravity) / sum;
    pitchInertia += mass * std::pow(centerOfGravity - center, 2) + other.pitchInertia
                    + other.mass * std::pow(other.centerOfGravity - center, 2);
    rollInertia += other.rollInertia;
    mass = sum;
    centerOfGravity = center;
}

MassProperties CylinderMass(double mass, double position, double length, double outerRadius, double innerRadius) {
    MassProperties m;
    m.mass = mass;
    m.centerOfGravity = position + length / 2.0;
    const double r2 = outerRadius * outerRadius + innerRadius * innerRadius;
    m.rollInertia = mass * r2 / 2.0;
    m.pitchInertia = mass * (3.0 * r2 + length * length) / 12.0;
    return m;
}

MassProperties AroundRocket(const SideGroup& side, const MassProperties& one) {
    MassProperties all;
    all.mass = side.count * one.mass;
    all.centerOfGravity = side.position + one.centerOfGravity;
    const double around = all.mass * side.distance * side.distance;
    all.rollInertia = side.count * one.rollInertia + around;
    all.pitchInertia = side.count * one.pitchInertia + around / 2.0; // The mean of all directions
    return all;
}

MassProperties SideMass(const SideGroup& side) { return AroundRocket(side, EmptyMass(side.design)); }

std::vector<PlacedMass> PartsOf(const RocketDesign& design, int stage) {
    std::vector<PlacedMass> parts;
    double start = 0.0;
    for (const BodySection& s : design.body) {
        if (s.stage == stage) {
            parts.push_back({start, start + s.length, SectionMass(s, start)});
        }
        start += s.length;
    }
    for (const FinSet& f : design.fins) {
        if (f.stage == stage) {
            parts.push_back({f.position, f.position + f.RootChord(), FinSetMass(design, f)});
        }
    }
    for (const LaunchLug& l : design.lugs) {
        if (l.stage != stage) {
            continue;
        }
        const double area = std::numbers::pi * (l.outerRadius * l.outerRadius - l.innerRadius * l.innerRadius);
        MassProperties lug = CylinderMass(l.density * area * l.length, l.position, l.length, l.outerRadius,
                                          l.innerRadius);
        const double offset = design.RadiusAt(l.position) + l.outerRadius;
        lug.rollInertia += lug.mass * offset * offset;
        lug.pitchInertia += lug.mass * offset * offset / 2.0;
        parts.push_back({l.position, l.position + l.length, lug});
    }
    for (const RailButton& b : design.buttons) {
        if (b.stage != stage) {
            continue;
        }
        MassProperties button = CylinderMass(b.density * b.Volume(), b.position - b.outerRadius, 2.0 * b.outerRadius,
                                             b.outerRadius, 0.0);
        const double offset = design.RadiusAt(b.position) + 0.5 * b.height;
        button.rollInertia += button.mass * offset * offset;
        button.pitchInertia += button.mass * offset * offset / 2.0;
        parts.push_back({b.position - b.outerRadius, b.position + b.outerRadius, button});
    }
    for (const MassItem& m : design.masses) {
        if (m.stage == stage) {
            parts.push_back({m.position, m.position + m.length,
                             CylinderMass(m.mass, m.position, m.length, m.radius, m.innerRadius)});
        }
    }
    for (const SideGroup& s : design.sides) {
        if (s.stage == stage && !s.dropsOff) {
            parts.push_back({s.position, s.position + s.design.BodyLength(), SideMass(s)});
        }
    }
    return parts;
}

MassProperties StageMass(const RocketDesign& design, int stage) {
    MassProperties total;
    for (const PlacedMass& part : PartsOf(design, stage)) {
        total.Add(part.mass);
    }
    return total;
}

MassProperties EmptyMass(const RocketDesign& design) {
    MassProperties total;
    for (int i = 0; i < design.StageCount(); ++i) {
        total.Add(StageMass(design, i));
    }
    for (const SideGroup& s : design.sides) {
        if (s.dropsOff) {
            total.Add(SideMass(s));
        }
    }
    return total;
}

} // namespace spark3d::rocketry
