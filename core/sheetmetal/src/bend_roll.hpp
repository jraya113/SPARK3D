#pragma once

#include "sheet_geometry.hpp"

#include <gp_Ax1.hxx>
#include <gp_Ax3.hxx>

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

} // namespace spark3d::sheetmetal
