#pragma once

#include "spark3d/bim/ifc_document.hpp"
#include "spark3d/bim/model_diff.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace spark3d::bim {

enum class DrawingUnitSystem {
    Metric,
    Imperial,
};

struct TagBox {
    std::string id;
    double x = 0.0;       // Center X in px
    double y = 0.0;       // Center Y in px
    double width = 22.0;  // Bounding box width in px
    double height = 22.0; // Bounding box height in px
    double anchorX = 0.0; // Original element anchor X in px
    double anchorY = 0.0; // Original element anchor Y in px
};

struct Drawing2DOptions {
    int canvasWidthPx = 1200;
    int canvasHeightPx = 900;
    double marginPx = 90.0;
    bool showGridLines = true;
    bool showDimensions = true;
    bool showChainDimensions = true;
    bool showMaterialHatching = true;
    bool showClashes = false; // Colors colliding parts red. Not for sheets that go to a building site.
    bool showHeader = true;
    bool showTitleBlock = true;
    bool showOuterBorder = true;
    DrawingUnitSystem units = DrawingUnitSystem::Metric;
    const ModelDiffReport* revisionDiff = nullptr;
    std::string revisionLabel = "REV 1";
};

enum class ElevationDirection {
    North,
    South,
    East,
    West,
};

/// Pure headless C++20 Revit-style 2D architectural/structural drawing generator (zero Qt).
/// Produces clean, printable SVG sheets directly from the Native-IFC4 `IfcDocument`.
class Drawing2DGenerator {
public:
    /// Formats a length in meters as Metric ("4.50 m") or Imperial ft-in ("14'-9 1/8\"").
    [[nodiscard]] static std::string FormatLength(double meters, DrawingUnitSystem units, int metricDecimals = 2);

    /// Formats an area in square meters as Metric ("24.00 m&#178;") or Imperial ("258.3 sq ft").
    [[nodiscard]] static std::string FormatArea(double sqMeters, DrawingUnitSystem units);

    /// Deterministic AABB collision-avoidance pass that separates overlapping 2D tag boxes.
    /// Returns the number of separation adjustments performed.
    static int ResolveTagCollisions(
        std::vector<TagBox>& tags,
        int maxIterations = 24,
        double paddingPx = 4.0);

    /// Generates an SVG scalloped revision cloud path enclosing the given screen rectangle.
    [[nodiscard]] static std::string BuildRevisionCloudPath(
        double x,
        double y,
        double width,
        double height,
        double arcRadiusPx = 10.0);

    /// Generates a 2D Floor Plan SVG for `levelGlobalId` with grid bubbles,
    /// walls, columns, hosted doors/windows, MEP overlays, room labels, and title block.
    [[nodiscard]] static Result<std::string> GenerateFloorPlanSvg(
        const IfcDocument& doc,
        const std::string& levelGlobalId,
        const Drawing2DOptions& options = {});

    /// Generates a vertical Building Section SVG sliced along `cutAxis` ('X' or 'Y')
    /// at `cutPositionMeters`, including level datum lines and elevation tags.
    [[nodiscard]] static Result<std::string> GenerateSectionSvg(
        const IfcDocument& doc,
        char cutAxis,
        double cutPositionMeters,
        const Drawing2DOptions& options = {});

    /// Generates an exterior orthographic Building Elevation SVG (painter's sorted
    /// back-to-front with level datum lines, glazing tint, and title block).
    [[nodiscard]] static Result<std::string> GenerateElevationSvg(
        const IfcDocument& doc,
        ElevationDirection direction,
        const Drawing2DOptions& options = {});

    /// Generates a 2D Reflected Ceiling Plan (RCP) SVG with 600x1200mm ceiling grid,
    /// lighting troffers, HVAC diffusers, walls, and columns.
    [[nodiscard]] static Result<std::string> GenerateRcpSvg(
        const IfcDocument& doc,
        const std::string& levelGlobalId,
        const Drawing2DOptions& options = {});

    [[nodiscard]] static Result<bool> WriteSvgFile(
        const std::string& svgContent,
        const std::filesystem::path& outputPath);
};

} // namespace spark3d::bim
