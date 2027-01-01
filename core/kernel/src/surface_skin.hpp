#pragma once

#include "spark3d/kernel/surface_blend.hpp"
#include "surface_jet.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <GCPnts_AbscissaPoint.hxx>
#include <Geom_BSplineSurface.hxx>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <functional>
#include <optional>
#include <vector>

// Private to core/kernel: a surface between rows of points.
namespace spark3d::kernel::blending {

using Poles = std::vector<gp_Pnt>;

inline constexpr double kExact = 1.0e-5;  // How closely a new surface keeps to what it should be, in mm
inline constexpr double kSewing = 1.0e-4;
inline constexpr double kStraight = 1.0e-3; // Edges that turn less than this, in radians, follow on smoothly

/// The knots across the curves. All curves of one surface share them.
struct AcrossKnots {
    int degree = 1;
    std::vector<double> values{0.0, 1.0};
    std::vector<int> counts{2, 2};
};

/// The surface whose curve at u has the poles `curve(u)`. A closed one asks for some curves before 0
/// and after 1, so that it closes smoothly. Null when it can't be made exactly enough.
occ::handle<Geom_BSplineSurface> Skin(const std::function<std::optional<Poles>(double)>& curve, bool closed, const AcrossKnots& across);

/// The first poles of a curve of this degree over a span, from its derivatives where it starts.
Poles FirstPoles(const gp_Pnt& start, const std::vector<gp_Vec>& derivatives, int degree, double span);

struct Link {
    FaceBorder border;
    std::vector<FaceBorder> all; // Of both faces
    double length = 0.0;
    bool turned = false;         // Runs against the parameter of the edge

    [[nodiscard]] double ParameterAt(double part) const {
        const BRepAdaptor_Curve curve(border.edge);
        const double from = turned ? 1.0 - part : part;
        if (from <= 0.0 || from >= 1.0) {
            return from <= 0.0 ? border.first : border.last;
        }
        return GCPnts_AbscissaPoint(curve, from * length, border.first, border.first + from * (border.last - border.first), 1.0e-9).Parameter();
    }
    [[nodiscard]] gp_Pnt PointAt(double part) const { return BRepAdaptor_Curve(border.edge).Value(ParameterAt(part)); }
    [[nodiscard]] gp_Vec RunAt(double part) const {
        gp_Pnt at;
        gp_Vec run;
        BRepAdaptor_Curve(border.edge).D1(ParameterAt(part), at, run);
        return turned ? run.Reversed() : run;
    }
};

struct Chain {
    std::vector<Link> links;
    std::vector<double> ends; // Where each link ends, from 0 to 1
    bool closed = false;
    double shift = 0.0;       // Where the chain starts. Only for a single edge that closes smoothly

    [[nodiscard]] bool IsRound() const {
        return closed && links.size() == 1 && links.front().RunAt(0.0).Angle(links.front().RunAt(1.0)) < kStraight;
    }
    void SpreadByLength() {
        double total = 0.0;
        for (const auto& link : links) {
            total += link.length;
        }
        double sum = 0.0;
        ends.clear();
        for (const auto& link : links) {
            sum += link.length;
            ends.push_back(sum / total);
        }
        ends.back() = 1.0;
    }
    void Turn() {
        std::reverse(links.begin(), links.end());
        for (auto& link : links) {
            link.turned = !link.turned;
        }
        SpreadByLength();
    }
    struct Place {
        const Link* link = nullptr;
        double part = 0.0;
    };
    /// `near` lies in the link that is meant, for a place where two of them meet.
    [[nodiscard]] Place At(double place, double near) const {
        if (IsRound()) {
            const double at = place + shift;
            return {&links.front(), at - std::floor(at)};
        }
        std::size_t i = 0;
        while (i + 1 < links.size() && ends[i] < near) {
            ++i;
        }
        const double start = i == 0 ? 0.0 : ends[i - 1];
        return {&links[i], std::clamp((place - start) / (ends[i] - start), 0.0, 1.0)};
    }
    [[nodiscard]] gp_Pnt PointAt(double place) const {
        const Place at = At(place, place);
        return at.link->PointAt(at.part);
    }
};

Result<Chain> ChainOf(const BlendRim& rim);

/// Whether two links that follow on each other have a corner between them, or their faces do.
bool HasCorner(const Chain& chain);

/// Turns and shifts `b` so that it runs along `a`, and lets corners meet corners when both have as many.
void Align(Chain& a, Chain& b);

/// The poles at one end of the curve across the blend, from the edge on.
std::optional<Poles> EndPoles(const Chain::Place& place, const BlendRim& rim, int degree, double distance);

} // namespace spark3d::kernel::blending
