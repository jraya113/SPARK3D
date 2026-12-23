#pragma once

#include "sheet_geometry.hpp"
#include "spark3d/sheetmetal/sheetmetal_types.hpp"

#include <gp_Ax1.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec2d.hxx>

#include <map>
#include <optional>
#include <utility>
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

/// The pieces of the middle line of a bend that lie on the sheet, as distances from `start` along the
/// bend. AlongBend is that direction in the flat sheet.
[[nodiscard]] std::vector<std::pair<double, double>> MiddleSpans(const SheetRegion& bend);
[[nodiscard]] gp_Vec2d AlongBend(const SheetRegion& bend);

/// The bend that each region belongs to, counted from 0, and -1 for flat pieces. A cutout can part a
/// bend into several faces.
[[nodiscard]] std::vector<int> NumberBends(const std::vector<SheetRegion>& regions);

/// A line for forming on one of the flat pieces, on the side that faces the viewer.
struct PlacedMark {
    int mark = 0; // In SheetDevelopment::marks
    int region = 0;
    gp_Pnt from;
    gp_Pnt to;
};

struct PlacedPunch {
    int punch = 0; // In SheetDevelopment::punches
    int region = 0;
    gp_Pnt at;
};

struct SheetDevelopment {
    TopoDS_Solid solid;
    double thickness = 0.0;
    double kFactor = 0.44;
    std::vector<SheetRegion> regions; // The first one stays in place
    std::vector<kernel::ProfileCurve> outline;
    std::vector<kernel::ProfileCurve> forms;
    std::vector<FormingMark> marks; // With `up` as the viewer of the flat sheet sees it
    std::vector<PlacedMark> placedMarks;
    int lostMarks = 0;
    std::vector<PunchMark> punches;   // With `up` as the viewer of the flat sheet sees it
    std::vector<PlacedPunch> placedPunches;
    std::map<int, int> walls; // Of openings and raised shapes: the index of the face and of its region
};

} // namespace spark3d::sheetmetal
