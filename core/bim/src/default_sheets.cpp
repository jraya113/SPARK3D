#include "spark3d/bim/sheet_composer.hpp"
#include "drawing_svg.hpp"
#include "spark3d/bim/building_systems.hpp"

#include <algorithm>

// The sheets that a building gets without asking.
namespace spark3d::bim {

DrawingSheet SheetComposer::BuildDefaultA101Sheet(const IfcDocument& doc) {
    DrawingSheet sheet;
    sheet.sheetNumber = "A101";
    sheet.sheetTitle = "Architectural Plan, Section & Elevation";

    const std::string lvl1 = doc.Levels().empty() ? "LVL_1" : doc.Levels().front().globalId;
    sheet.viewports.push_back({
        "Level 1 Floor Plan",
        SheetViewKind::FloorPlan,
        lvl1,
        'Y',
        MiddleCut(doc, 'Y'),
        ElevationDirection::South,
        "Not to scale",
        36.0, 36.0, 620.0, 480.0
    });
    sheet.viewports.push_back({
        "South Elevation",
        SheetViewKind::Elevation,
        lvl1,
        'Y',
        MiddleCut(doc, 'Y'),
        ElevationDirection::South,
        "Not to scale",
        676.0, 36.0, 620.0, 480.0
    });
    sheet.viewports.push_back({
        "Building Section A-A",
        SheetViewKind::Section,
        lvl1,
        'Y',
        MiddleCut(doc, 'Y'),
        ElevationDirection::South,
        "Not to scale",
        36.0, 560.0, 1260.0, 480.0
    });
    return sheet;
}

DrawingSheet SheetComposer::BuildDefaultS101Sheet(const IfcDocument& doc) {
    DrawingSheet sheet;
    sheet.sheetNumber = "S101";
    sheet.sheetTitle = "Structural Framing Plans & East Elevation";

    const std::string lvl1 = doc.Levels().empty() ? "LVL_1" : doc.Levels().front().globalId;
    const std::string lvl2 = doc.Levels().size() > 1 ? doc.Levels()[1].globalId : lvl1;
    sheet.viewports.push_back({
        "Level 1 Foundation / Framing Plan",
        SheetViewKind::FloorPlan,
        lvl1,
        'Y',
        MiddleCut(doc, 'Y'),
        ElevationDirection::East,
        "Not to scale",
        36.0, 36.0, 620.0, 480.0
    });
    sheet.viewports.push_back({
        "Level 2 Framing Plan",
        SheetViewKind::FloorPlan,
        lvl2,
        'Y',
        MiddleCut(doc, 'Y'),
        ElevationDirection::East,
        "Not to scale",
        676.0, 36.0, 620.0, 480.0
    });
    sheet.viewports.push_back({
        "East Structural Elevation",
        SheetViewKind::Elevation,
        lvl1,
        'X',
        MiddleCut(doc, 'X'),
        ElevationDirection::East,
        "Not to scale",
        36.0, 560.0, 1260.0, 480.0
    });
    return sheet;
}

DrawingSheet SheetComposer::BuildDefaultM101Sheet(const IfcDocument& doc) {
    DrawingSheet sheet;
    sheet.sheetNumber = "M101";
    sheet.sheetTitle = "MEP Coordination & Clash Section";
    sheet.showClashes = true;

    const std::string lvl1 = doc.Levels().empty() ? "LVL_1" : doc.Levels().front().globalId;
    sheet.viewports.push_back({
        "Level 1 Mechanical / Clash Plan",
        SheetViewKind::FloorPlan,
        lvl1,
        'Y',
        MiddleCut(doc, 'Y'),
        ElevationDirection::North,
        "Not to scale",
        36.0, 36.0, 620.0, 480.0
    });
    sheet.viewports.push_back({
        "North Elevation",
        SheetViewKind::Elevation,
        lvl1,
        'Y',
        MiddleCut(doc, 'Y'),
        ElevationDirection::North,
        "Not to scale",
        676.0, 36.0, 620.0, 480.0
    });
    sheet.viewports.push_back({
        "Clash Coordination Section",
        SheetViewKind::Section,
        lvl1,
        'X',
        MiddleCut(doc, 'X'),
        ElevationDirection::North,
        "Not to scale",
        36.0, 560.0, 1260.0, 480.0
    });
    return sheet;
}

DrawingSheet SheetComposer::BuildDefaultA201Sheet(const IfcDocument& doc) {
    DrawingSheet sheet;
    sheet.sheetNumber = "A201";
    sheet.sheetTitle = "Exterior Elevations (N/S/E/W)";
    const std::string lvl1 = doc.Levels().empty() ? "LVL_1" : doc.Levels().front().globalId;
    sheet.viewports.push_back({"South Elevation", SheetViewKind::Elevation, lvl1, 'Y', MiddleCut(doc, 'Y'), ElevationDirection::South, "Not to scale", 36.0, 36.0, 620.0, 480.0});
    sheet.viewports.push_back({"North Elevation", SheetViewKind::Elevation, lvl1, 'Y', MiddleCut(doc, 'Y'), ElevationDirection::North, "Not to scale", 676.0, 36.0, 620.0, 480.0});
    sheet.viewports.push_back({"East Elevation",  SheetViewKind::Elevation, lvl1, 'X', MiddleCut(doc, 'X'), ElevationDirection::East,  "Not to scale", 36.0, 560.0, 620.0, 480.0});
    sheet.viewports.push_back({"West Elevation",  SheetViewKind::Elevation, lvl1, 'X', MiddleCut(doc, 'X'), ElevationDirection::West,  "Not to scale", 676.0, 560.0, 620.0, 480.0});
    return sheet;
}

DrawingSheet SheetComposer::BuildDefaultA301Sheet(const IfcDocument& doc) {
    DrawingSheet sheet;
    sheet.sheetNumber = "A301";
    sheet.sheetTitle = "Reflected Ceiling Plan & Wall Section Details";
    const std::string lvl1 = doc.Levels().empty() ? "LVL_1" : doc.Levels().front().globalId;
    sheet.viewports.push_back({
        "Level 1 Reflected Ceiling Plan (RCP)",
        SheetViewKind::ReflectedCeilingPlan,
        lvl1, 'Y', MiddleCut(doc, 'Y'), ElevationDirection::South, "Not to scale",
        36.0, 36.0, 620.0, 480.0
    });
    sheet.viewports.push_back({
        "Wall Section Detail — West Facade",
        SheetViewKind::Section,
        lvl1, 'X', MiddleCut(doc, 'X'), ElevationDirection::West, "Not to scale",
        676.0, 36.0, 620.0, 480.0
    });
    sheet.viewports.push_back({
        "Transverse Structural / Enclosure Section",
        SheetViewKind::Section,
        lvl1, 'Y', MiddleCut(doc, 'Y'), ElevationDirection::South, "Not to scale",
        36.0, 560.0, 1260.0, 480.0
    });
    return sheet;
}

DrawingSheet SheetComposer::BuildDefaultS201Sheet(const IfcDocument& doc) {
    DrawingSheet sheet;
    sheet.sheetNumber = "S201";
    sheet.sheetTitle = "Foundation Plan & Bearing Schedule";
    const std::string lvl1 = doc.Levels().empty() ? "LVL_1" : doc.Levels().front().globalId;
    sheet.viewports.push_back({"Foundation / Column Grid Plan", SheetViewKind::FloorPlan, lvl1, 'Y', MiddleCut(doc, 'Y'), ElevationDirection::South, "Not to scale", 36.0, 36.0, 1260.0, 480.0});
    sheet.viewports.push_back({"Foundation Section A-A", SheetViewKind::Section, lvl1, 'Y', MiddleCut(doc, 'Y'), ElevationDirection::South, "Not to scale", 36.0, 560.0, 1260.0, 480.0});
    return sheet;
}

DrawingSheet SheetComposer::BuildDefaultE101Sheet(const IfcDocument& doc) {
    DrawingSheet sheet;
    sheet.sheetNumber = "E101";
    sheet.sheetTitle = "Lighting & Power Plan";
    // The lamps are placed in rooms, so a level without any has nothing to show.
    std::vector<IfcLevel> levels;
    for (const auto& level : doc.Levels()) {
        const bool hasRoom = std::any_of(doc.Elements().begin(), doc.Elements().end(), [&](const IfcElement& each) {
            return each.type == IfcElementType::Space && each.levelGlobalId == level.globalId;
        });
        if (hasRoom && levels.size() < 2) {
            levels.push_back(level);
        }
    }
    if (levels.empty() && !doc.Levels().empty()) {
        levels.push_back(doc.Levels().front());
    }
    if (levels.empty()) {
        levels.push_back({"LVL_1", "Level 1", 0.0});
    }
    const double width = levels.size() == 1 ? 1260.0 : 620.0;
    double left = 36.0;
    for (const auto& level : levels) {
        sheet.viewports.push_back({level.name + " Lighting", SheetViewKind::ReflectedCeilingPlan, level.globalId, 'Y', MiddleCut(doc, 'Y'), ElevationDirection::South, "Not to scale", left, 36.0, width, 960.0});
        left += width + 20.0;
    }
    return sheet;
}

} // namespace spark3d::bim
