#pragma once

#include "spark3d/bim/ifc_document.hpp"
#include "spark3d/drawing/drawing.hpp"
#include "spark3d/drawing/view_geometry.hpp"

#include <string>
#include <vector>

/// Plans, sections and elevations of buildings in SPARK3D's own drawings
namespace spark3d::bim_engines {

/// Draws the views of a building for the model of a drawing. `buildingText` is the building as the document keeps it, and is
/// read when the first view needs it. `source`: the number of the file in the drawing.
[[nodiscard]] drawing::BuildingPainter PainterFor(std::string buildingText, int source = 0, bool imperial = false);

struct BuildingSheets {
    double width = 420.0; // Of the paper, in mm
    double height = 297.0;
    double scale = 0.0;               // Such as 0.02 for 1:50. 0 takes the largest usual one that has room for the plans
    std::vector<std::string> levels;  // Empty for all that have parts
    bool plans = true;
    bool ceilings = false;
    bool elevations = true;
    bool sections = true; // One along the building and one across
    bool dimensions = true;
    bool imperial = false;
};

/// The usual scales of buildings, largest first
[[nodiscard]] const std::vector<double>& BuildingScales(bool imperial);

/// A drawing with a sheet for each plan and further ones for the elevations and the sections. Its dimensions follow the
/// building. Fails when the building is empty or the paper too small.
[[nodiscard]] kernel::Result<drawing::Drawing> DrawingOf(const bim::IfcDocument& building, const BuildingSheets& wish);

/// Adds dimensions beside a plan: along each side the openings, the walls and the whole length. Returns how many.
int AddPlanDimensions(drawing::Drawing& drawing, drawing::Sheet& sheet, const drawing::View& view, const drawing::ViewGeometry& geometry,
                      const bim::IfcDocument& building);

} // namespace spark3d::bim_engines
