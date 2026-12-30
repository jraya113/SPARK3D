#pragma once

#include "spark3d/bim/drawing_2d.hpp"
#include "spark3d/bim/ifc_document.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace spark3d::bim {

enum class SheetViewKind {
    FloorPlan,
    Section,
    Elevation,
    ReflectedCeilingPlan,
};

struct SheetViewport {
    std::string viewTitle;
    SheetViewKind kind = SheetViewKind::FloorPlan;
    std::string levelGlobalId;             // For FloorPlan
    char cutAxis = 'Y';                    // For Section
    double cutPositionMeters = 6.0;        // For Section
    ElevationDirection elevationDir = ElevationDirection::South; // For Elevation
    std::string scaleLabel = "Not to scale"; // Views are made to fit their place
    // Placement box in sheet pixel coordinates
    double x = 40.0;
    double y = 40.0;
    double width = 700.0;
    double height = 500.0;
};

struct RevisionEntry {
    std::string revisionId;   // e.g. "A", "01"
    std::string description;  // e.g. "Issued for Permit"
    std::string date;         // e.g. "2026-12-29"
};

/// The fields of the title block stay empty until the user fills them in.
struct DrawingSheet {
    std::string sheetNumber = "A101";
    std::string sheetTitle = "Ground Floor Plan & Elevations";
    std::string clientName;
    std::string projectAddress;
    std::string drawnBy;
    std::string checkedBy;
    std::string issueDate;
    int sheetWidthPx = 1600;
    int sheetHeightPx = 1100;
    std::vector<SheetViewport> viewports;
    std::vector<RevisionEntry> revisions;
    std::vector<std::string> keynotes;
    bool showClashes = false; // Colors colliding parts red
};

/// Pure headless C++20 Revit-style Sheet Composer (zero Qt).
/// Composes multiple 2D viewports (Floor Plans, Sections, Elevations) onto a
/// standardized drawing sheet with a right-side title block, revision table,
/// north arrow, and view callout labels.
class SheetComposer {
public:
    [[nodiscard]] static Result<std::string> ComposeSheetSvg(
        const IfcDocument& doc,
        const DrawingSheet& sheet);

    /// Convenience factory for a standard A101 sheet with Level 1 Plan,
    /// South Elevation, and Y=6.0m Building Section.
    [[nodiscard]] static DrawingSheet BuildDefaultA101Sheet(const IfcDocument& doc);

    /// Convenience factory for a standard S101 Structural Framing sheet.
    [[nodiscard]] static DrawingSheet BuildDefaultS101Sheet(const IfcDocument& doc);

    /// Convenience factory for a standard M101 MEP Coordination sheet.
    [[nodiscard]] static DrawingSheet BuildDefaultM101Sheet(const IfcDocument& doc);

    /// Convenience factory for a standard A201 4-Elevation sheet (N/S/E/W).
    [[nodiscard]] static DrawingSheet BuildDefaultA201Sheet(const IfcDocument& doc);

    /// Convenience factory for a standard A301 Wall Section / RCP & Detail sheet.
    [[nodiscard]] static DrawingSheet BuildDefaultA301Sheet(const IfcDocument& doc);

    /// Convenience factory for S201 Foundation Plan & Footing Schedule sheet.
    [[nodiscard]] static DrawingSheet BuildDefaultS201Sheet(const IfcDocument& doc);

    /// Convenience factory for E101 Lighting & Power Plan sheet.
    [[nodiscard]] static DrawingSheet BuildDefaultE101Sheet(const IfcDocument& doc);

    /// Generates a vector G001 Cover Sheet SVG with project info, Sheet Index, and KPIs.
    [[nodiscard]] static Result<std::string> ComposeCoverSheetSvg(const IfcDocument& doc);

    /// Generates a vector P201 Code Compliance, Structural & Energy Summary Sheet SVG.
    [[nodiscard]] static Result<std::string> ComposeComplianceSheetSvg(const IfcDocument& doc);

    /// Generates a vector C101 Site & Stormwater Plan Sheet SVG.
    [[nodiscard]] static Result<std::string> ComposeSiteSheetSvg(const IfcDocument& doc);

    /// Generates a vector A401 Enlarged Stair / Core Detail Sheet SVG.
    [[nodiscard]] static Result<std::string> ComposeStairDetailSheetSvg(const IfcDocument& doc);

    /// Generates a vector M201 Plumbing Riser Schematic Sheet SVG.
    [[nodiscard]] static Result<std::string> ComposePlumbingRiserSheetSvg(const IfcDocument& doc);

    /// Generates a vector A501 Door & Window Types Elevation Legend Sheet SVG.
    [[nodiscard]] static Result<std::string> ComposeDoorWindowLegendSheetSvg(const IfcDocument& doc);

    /// Generates a vector P101 Schedule Sheet SVG (Door/Window, Rooms, QTO & Cost).
    [[nodiscard]] static Result<std::string> ComposeScheduleSheetSvg(const IfcDocument& doc);

    struct SheetName {
        std::string number;
        std::string title;
    };
    /// Every sheet that ComposeByNumber can make, in the order of a set of plans.
    [[nodiscard]] static const std::vector<SheetName>& AllSheets();
    [[nodiscard]] static Result<std::string> ComposeByNumber(const IfcDocument& doc, const std::string& number);

    [[nodiscard]] static Result<bool> WriteSheetSvg(
        const std::string& svgContent,
        const std::filesystem::path& outputPath);
};

} // namespace spark3d::bim
