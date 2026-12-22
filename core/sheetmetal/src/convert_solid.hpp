#pragma once

#include "sheet_geometry.hpp"
#include "spark3d/sheetmetal/sheetmetal_types.hpp"

#include <set>
#include <vector>

namespace spark3d::sheetmetal {

/// A flat face and one of its straight edges.
struct Border {
    int face = -1;
    gp_Vec normal;
    gp_Vec inwards; // Along the face, away from the edge
};

/// A straight edge between two flat faces that are not in one plane.
struct Crease {
    int edge = -1;
    gp_Pnt from;
    gp_Pnt to;
    gp_Vec along;
    double length = 0.0;
    Border sides[2];
    double turn = 0.0; // Radians a sheet bends here
    bool isConvex = true;
    bool isOnOutline = true; // Of both faces, so not at a hole

    [[nodiscard]] bool Touches(int face) const { return sides[0].face == face || sides[1].face == face; }
    [[nodiscard]] const Border& Of(int face) const { return sides[sides[0].face == face ? 0 : 1]; }
    [[nodiscard]] bool HasEnd(const gp_Pnt& p) const {
        return p.Distance(from) < kLengthTolerance || p.Distance(to) < kLengthTolerance;
    }
};

[[nodiscard]] std::vector<Crease> FindCreases(const TopoDS_Shape& solid);

/// The faces of the sheet and the creases that hold them together.
struct Layout {
    std::set<int> faces;
    std::vector<Crease> bends;
    std::vector<Crease> cuts; // Between two faces of the sheet
};

/// The plates and bends of a sheet that covers the faces of `solid`. It uses the thickness, the radius,
/// the gap and the side of `spec`.
[[nodiscard]] kernel::Result<TopoDS_Shape> CoverSolid(const TopoDS_Shape& solid, const ConvertSpec& spec, Layout layout);

} // namespace spark3d::sheetmetal
