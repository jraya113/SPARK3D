#pragma once

#include "spark3d/document/document_types.hpp"
#include "spark3d/sheetmetal/sheetmetal_types.hpp"

#include <TopoDS_Shape.hxx>
#include <gp_Dir.hxx>
#include <gp_Lin.hxx>
#include <gp_Pnt.hxx>

#include <string>
#include <vector>

namespace spark3d::recognition {

/// A bend of a finished sheet metal part, or several in a row around one axis.
struct SheetBend {
    gp_Lin axis;
    double low = 0.0; // Its ends along the axis, from the location of the axis
    double high = 0.0;
};

/// The bends with this radius on the inside.
[[nodiscard]] std::vector<SheetBend> BendsIn(const TopoDS_Shape& part, double radius);

/// An edge of a sheet where the finished part has a bend.
struct FlangePlace {
    std::string edgeId;
    sheetmetal::BendPosition position = sheetmetal::BendPosition::FromEdge;
    double edgeLength = 0.0;
    double start = 0.0; // Where the bend begins and ends, from the start of the edge
    double end = 0.0;
    double extension = 0.0; // How far the sheet has to grow first, because the bend is away from its edge
    gp_Pnt corner; // The start of the edge
    gp_Dir way;    // Along the edge
    gp_Dir up;     // Square to the sheet, to the side that it folds to
    gp_Dir out;    // Away from the sheet
};

/// Where flanges go on a sheet, so that they get the bends of the finished part. `angle` is in radians.
[[nodiscard]] std::vector<FlangePlace> FlangePlacesOn(
    const TopoDS_Shape& sheet, const std::vector<document::EdgeRef>& edges, const std::vector<SheetBend>& bends,
    double thickness, double radius, double angle);

} // namespace spark3d::recognition
