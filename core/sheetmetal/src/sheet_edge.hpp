#pragma once

#include "sheet_geometry.hpp"
#include "spark3d/sheetmetal/sheetmetal_types.hpp"

#include <utility>

namespace spark3d::sheetmetal {

constexpr double kSmallestRadius = 0.01; // A bend without a radius has no inside face to unfold

/// An edge of the sheet. Its own frame: `along` it, `out` of the sheet, and `up` to the side that
/// was picked. The origin is the start of the edge.
struct SheetEdge {
    gp_Pnt origin;
    gp_Vec along;
    gp_Vec out;
    gp_Vec up;
    double length = 0.0;
    double thickness = 0.0;

    [[nodiscard]] gp_Pnt At(double a, double o, double u) const {
        return origin.Translated(along * a + out * o + up * u);
    }
};

[[nodiscard]] kernel::Result<SheetEdge> ReadEdge(const TopoDS_Solid& solid, const TopoDS_Edge& edge);

/// The part of the sheet that contains the middle of the edge, `inset` mm behind it.
[[nodiscard]] std::pair<double, double> SpanBehind(const TopoDS_Solid& solid, const SheetEdge& edge, double inset);

/// A block between two places in each direction of the edge.
[[nodiscard]] TopoDS_Shape Block(const SheetEdge& edge, double a1, double a2, double o1, double o2, double u1, double u2);

/// A slot beside the end of the bend, `into` the sheet. `side` is -1 before and 1 behind the bend.
[[nodiscard]] TopoDS_Shape Relief(const SheetEdge& edge, BendReliefType type, double end, double side, double width,
                                  double depth, double bendAt);

} // namespace spark3d::sheetmetal
