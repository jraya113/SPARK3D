#include "shape_impl.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/kernel/occt_shape.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <BRep_Tool.hxx>
#include <Geom_Curve.hxx>
#include <NCollection_IndexedMap.hxx>
#include <Standard_Failure.hxx>
#include <TopExp.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS.hxx>
#include <gp_XYZ.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace spark3d::kernel {

namespace {

constexpr double kSame = 1.0e-4; // mm

/// Both ends and a point between them, for each edge. A copy has them in the same order, also when it is mirrored.
std::vector<gp_XYZ> PointsOfEdges(const TopoDS_Shape& shape) {
    NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher> edges;
    TopExp::MapShapes(shape, TopAbs_EDGE, edges);
    std::vector<gp_XYZ> out;
    for (int i = 1; i <= edges.Extent(); ++i) {
        double from = 0.0;
        double to = 0.0;
        const auto curve = BRep_Tool::Curve(TopoDS::Edge(edges(i)), from, to);
        if (curve.IsNull()) {
            continue; // The tip of a cone
        }
        constexpr double kBetween = 0.37; // Not the middle, where a circle could be turned around
        for (const double part : {0.0, kBetween, 1.0}) {
            out.push_back(curve->Value(from + part * (to - from)).XYZ());
        }
    }
    return out;
}

/// Two directions at right angles and the one across both
using Axes = std::array<gp_XYZ, 3>;

std::optional<Axes> AxesThrough(const gp_XYZ& start, const gp_XYZ& along, const gp_XYZ& beside) {
    gp_XYZ x = along - start;
    const double length = x.Modulus();
    if (length < kSame) {
        return std::nullopt;
    }
    x /= length;
    gp_XYZ y = beside - start;
    y -= x * y.Dot(x);
    const double width = y.Modulus();
    if (width < kSame) {
        return std::nullopt;
    }
    y /= width;
    return Axes{x, y, x.Crossed(y)};
}

} // namespace

std::optional<WayToLike> WayToLikeShape(const Shape& shape, const Shape& copy) {
    if (shape.IsNull() || copy.IsNull() || IsMesh(shape) || IsMesh(copy)) {
        return std::nullopt;
    }
    try {
        const auto was = PointsOfEdges(UnwrapShape(shape));
        const auto now = PointsOfEdges(UnwrapShape(copy));
        if (was.size() != now.size() || was.empty()) {
            return std::nullopt;
        }
        // Three points far from each other, so that small differences do not turn the axes.
        const auto farthest = [&](const auto& distance) {
            return static_cast<std::size_t>(std::max_element(was.begin(), was.end(), [&](const auto& a, const auto& b) { return distance(a) < distance(b); }) - was.begin());
        };
        const auto along = farthest([&](const gp_XYZ& p) { return (p - was[0]).SquareModulus(); });
        const auto beside = farthest([&](const gp_XYZ& p) { return (p - was[0]).Crossed(was[along] - was[0]).SquareModulus(); });
        const auto before = AxesThrough(was[0], was[along], was[beside]);
        const auto after = AxesThrough(now[0], now[along], now[beside]);
        if (!before || !after) {
            return std::nullopt;
        }
        for (const bool mirrored : {false, true}) {
            const auto turned = [&](const gp_XYZ& v) {
                return (*after)[0] * v.Dot((*before)[0]) + (*after)[1] * v.Dot((*before)[1]) + (*after)[2] * (mirrored ? -v.Dot((*before)[2]) : v.Dot((*before)[2]));
            };
            const gp_XYZ origin = now[0] - turned(was[0]);
            bool fits = true;
            for (std::size_t i = 0; fits && i < was.size(); ++i) {
                fits = (origin + turned(was[i]) - now[i]).Modulus() < kSame;
            }
            if (fits) {
                const gp_XYZ z = turned({0.0, 0.0, 1.0});
                const gp_XYZ x = turned({1.0, 0.0, 0.0});
                return WayToLike{{{origin.X(), origin.Y(), origin.Z()}, {z.X(), z.Y(), z.Z()}, {x.X(), x.Y(), x.Z()}}, mirrored};
            }
        }
    } catch (const Standard_Failure&) {
        return std::nullopt; // An edge without a usable curve
    }
    return std::nullopt;
}

} // namespace spark3d::kernel
