#pragma once

#include "sheet_geometry.hpp"
#include "spark3d/sheetmetal/sheetmetal_types.hpp"

#include <gp_Ax1.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec2d.hxx>

#include <optional>
#include <vector>

namespace spark3d::sheetmetal {

/// One face on the side of the sheet that faces the viewer, with its place in the flat sheet. That
/// side comes to lie at Z = 0 with the material below it.
struct SheetRegion {
    TopoDS_Face face;
    int faceIndex = -1;
    gp_Trsf toFlat; // Of a flat piece. Of a bend: of the plane that touches it where it begins
    bool isBend = false;
    int parent = -1; // The region that led here

    // Bends only. A turn around `axis` leads from the beginning of the bend to its end.
    gp_Ax1 axis;
    gp_Pnt start;           // On the line where the bend begins
    gp_Vec2d out;           // Across the bend in the flat sheet
    double angle = 0.0;     // Radians
    double innerRadius = 0.0;
    double neutralRadius = 0.0;
    bool up = true;

    /// Angle of a point around the axis, from the beginning of the bend.
    [[nodiscard]] double TurnOf(const gp_Pnt& point) const;
    /// Where a point of the face comes to lie.
    [[nodiscard]] gp_Pnt Flatten(const gp_Pnt& point) const;
    /// The place of whatever follows the bend.
    [[nodiscard]] gp_Trsf AfterBend() const;
};

/// An edge of a region in the flat sheet. Nothing for an edge without length.
[[nodiscard]] std::optional<kernel::ProfileCurve> FlattenEdge(const SheetRegion& region, const TopoDS_Edge& edge);

struct SheetDevelopment {
    TopoDS_Solid solid;
    double thickness = 0.0;
    double kFactor = 0.44;
    std::vector<SheetRegion> regions; // The first one stays in place
    std::vector<kernel::ProfileCurve> outline;
    std::vector<kernel::ProfileCurve> forms;
};

} // namespace spark3d::sheetmetal
