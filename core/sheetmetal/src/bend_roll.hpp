#pragma once

#include "sheet_geometry.hpp"
#include "spark3d/sheetmetal/sheetmetal_types.hpp"

#include <gp_Ax1.hxx>
#include <gp_Ax3.hxx>

#include <optional>
#include <vector>

namespace spark3d::sheetmetal {

/// A bend between two flat pieces. In `frame`, X runs across the bend from its first line, Y along
/// it, and Z out of the sheet on the side that is seen. The material lies below Z = 0.
struct RollSpec {
    gp_Ax3 frame;
    double angle = 0.0; // Radians
    double innerRadius = 0.0;
    double neutralRadius = 0.0;
    double thickness = 0.0;
    bool up = true; // Bends towards Z
};

/// The axis of the bend. A positive turn bends the sheet.
[[nodiscard]] gp_Ax1 AxisOf(const RollSpec& roll);

/// Takes what follows the bend from its place in the flat sheet to its place in the bent one.
[[nodiscard]] gp_Trsf MoveBehind(const RollSpec& roll);

/// The bent piece of a flat face that lies in the plane Z = 0 of the frame. Null when that fails.
[[nodiscard]] TopoDS_Shape RollFace(const TopoDS_Face& flat, const RollSpec& roll);

/// A bend that lies flat in the sheet: where its material is, before it is bent.
struct OpenBend {
    RollSpec roll;
    TopoDS_Shape zone; // Everything in it is bent
    double low = 0.0;  // Its range along Y of the frame
    double high = 0.0;
};

struct OpenBends {
    std::vector<OpenBend> bends;
    gp_Pnt anchor; // On the piece that stays in place
};

/// Folds a flat sheet at all of the bends. Without an anchor, the piece before the first bend stays.
[[nodiscard]] kernel::Result<SheetEdit> FoldBends(
    const TopoDS_Solid& sheet, const std::vector<OpenBend>& bends, const std::optional<gp_Pnt>& anchor);

} // namespace spark3d::sheetmetal
