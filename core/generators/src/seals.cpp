#include "spark3d/generators/seals.hpp"

#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/outline_solids.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace spark3d::generators {

namespace {

using kernel::KernelAdapter;
using kernel::ProfileCurve;
using kernel::Shape;
using kernel::SketchCurveKind;
using kernel::Vec2;
using Made = kernel::Result<Shape>;

/// Depth and width as shares of the thickness, from the common tables for inch rings. In between, they
/// change evenly, which also covers metric rings.
struct Row {
    double thickness;
    double staticDepth, staticWidth;
    double movingDepth, movingWidth;
    double flatDepth, flatWidth;
    double corner; // mm
};
constexpr std::array kRows{
    Row{1.02, 0.71, 1.50, 0.80, 1.58, 0.71, 1.75, 0.15}, Row{1.78, 0.75, 1.50, 0.80, 1.36, 0.735, 1.75, 0.25},
    Row{2.62, 0.805, 1.42, 0.86, 1.41, 0.757, 1.65, 0.3}, Row{3.53, 0.813, 1.40, 0.87, 1.33, 0.77, 1.51, 0.4},
    Row{5.33, 0.824, 1.33, 0.883, 1.36, 0.80, 1.43, 0.7}, Row{6.99, 0.836, 1.27, 0.862, 1.36, 0.82, 1.29, 0.8},
};

double Between(double thickness, double Row::* value) {
    if (thickness <= kRows.front().thickness) {
        return kRows.front().*value;
    }
    for (std::size_t i = 1; i < kRows.size(); ++i) {
        const auto& a = kRows[i - 1];
        const auto& b = kRows[i];
        if (thickness <= b.thickness) {
            const double t = (thickness - a.thickness) / (b.thickness - a.thickness);
            return a.*value + t * (b.*value - a.*value);
        }
    }
    return kRows.back().*value;
}

/// Radius of the bottom of a groove around a round face
double Bottom(double diameter, const SealGroove& groove, bool inBore) { return 0.5 * diameter + (inBore ? groove.depth : -groove.depth); }

std::string Problem(double diameter, double thickness, const SealGroove& groove, SealUse use, bool inBore) {
    const double inside = use == SealUse::Flat ? 0.5 * (diameter - groove.width) : inBore ? 0.5 * diameter : 0.5 * diameter - groove.depth;
    return inside < thickness ? "This ring is too thick for the diameter" : "";
}

} // namespace

kernel::Result<SealGroove> GrooveFor(double thickness, SealUse use) {
    using Out = kernel::Result<SealGroove>;
    if (thickness < 0.5 || thickness > 20.0) {
        return Out::Failure("O-rings are 0.5 to 20 mm thick");
    }
    SealGroove g;
    g.depth = thickness * Between(thickness, use == SealUse::Static ? &Row::staticDepth : use == SealUse::Moving ? &Row::movingDepth : &Row::flatDepth);
    g.width = thickness * Between(thickness, use == SealUse::Static ? &Row::staticWidth : use == SealUse::Moving ? &Row::movingWidth : &Row::flatWidth);
    g.corner = std::min(Between(thickness, &Row::corner), 0.25 * g.depth);
    g.squeeze = 100.0 * (thickness - g.depth) / thickness;
    g.fill = 100.0 * std::numbers::pi * 0.25 * thickness * thickness / (g.depth * g.width);
    return Out::Success(g);
}

double RingFor(double diameter, double thickness, SealUse use, bool inBore) {
    const auto groove = GrooveFor(thickness, use);
    if (!groove) {
        return 0.0;
    }
    if (use == SealUse::Flat) {
        return diameter - thickness;
    }
    return inBore ? 2.0 * Bottom(diameter, groove.value, true) - 2.0 * thickness : 2.0 * Bottom(diameter, groove.value, false) / 1.02;
}

kernel::Result<Shape> MakeSealGroove(double diameter, double thickness, SealUse use, bool inBore) {
    const auto groove = GrooveFor(thickness, use);
    if (!groove) {
        return Made::Failure(groove.error);
    }
    const auto& g = groove.value;
    if (auto problem = Problem(diameter, thickness, g, use, inBore); !problem.empty()) {
        return Made::Failure(std::move(problem));
    }
    // The section with its bottom on the left, then turned to where the groove opens
    const double open = 1.0; // Beyond the face
    const double w = 0.5 * g.width;
    const double c = g.corner;
    std::vector<ProfileCurve> section{
        {SketchCurveKind::Line, {{g.depth + open, w}, {c, w}}, 0.0}, {SketchCurveKind::Arc, {{c, w - c}, {c, w}, {0.0, w - c}}, 0.0},
        {SketchCurveKind::Line, {{0.0, w - c}, {0.0, c - w}}, 0.0},  {SketchCurveKind::Arc, {{c, c - w}, {0.0, c - w}, {c, -w}}, 0.0},
        {SketchCurveKind::Line, {{c, -w}, {g.depth + open, -w}}, 0.0}, {SketchCurveKind::Line, {{g.depth + open, -w}, {g.depth + open, w}}, 0.0}};
    for (auto& curve : section) {
        for (auto& p : curve.points) {
            const double out = p.u; // From the bottom of the groove towards its opening
            if (use == SealUse::Flat) {
                p = {0.5 * diameter - p.v, out - g.depth};
            } else if (inBore) {
                p = {Bottom(diameter, g, true) - out, -p.v}; // Turned half around, so arcs keep their way
            } else {
                p = {Bottom(diameter, g, false) + out, p.v};
            }
        }
    }
    return kernel::TurnOutline(section);
}

kernel::Result<Shape> MakeSealRing(double diameter, double thickness, SealUse use, bool inBore) {
    const auto groove = GrooveFor(thickness, use);
    if (!groove) {
        return Made::Failure(groove.error);
    }
    const auto& g = groove.value;
    if (auto problem = Problem(diameter, thickness, g, use, inBore); !problem.empty()) {
        return Made::Failure(std::move(problem));
    }
    const double r = 0.5 * thickness;
    if (use == SealUse::Flat) {
        return KernelAdapter::MakeTorus(0.5 * diameter, r, {{0, 0, r - g.depth}, {0, 0, 1}});
    }
    return KernelAdapter::MakeTorus(Bottom(diameter, g, inBore) + (inBore ? -r : r), r, {{0, 0, 0}, {0, 0, 1}});
}

} // namespace spark3d::generators
