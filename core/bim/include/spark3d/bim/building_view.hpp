#pragma once

#include "spark3d/bim/ifc_document.hpp"
#include "spark3d/bim/point2.hpp"

#include <string>
#include <vector>

/// Plans, sections and elevations of a building as lines and texts. All sizes are in meters of the building, and where
/// a view shows a place depends only on the building and the direction, so views of the same direction line up.
namespace spark3d::bim {

struct ViewOfBuilding {
    enum class Kind { Plan,      // Seen from above, x to the right and y up
                      Ceiling,   // What hangs above the cut, laid out like the plan
                      Section,   // Seen from an upright plane that cuts the building
                      Elevation }; // The whole building, seen from the side
    Kind kind = Kind::Plan;
    std::string level;       // Of a plan or a ceiling
    double cutHeight = 1.2;  // Of a plan or a ceiling, above its level
    Vec3 at{};               // Sections: a place on the plane
    double direction = 90.0; // Sections and elevations: where one looks, in degrees counterclockwise from x. 90 looks along y.
    double depth = 0.0;      // Sections: how far one sees, or 0 for everything
    double scale = 50.0;     // Symbols and texts get their sizes for 1 to this.
    bool rooms = true;       // Names and areas
    bool marks = true;       // Of doors and windows
    bool grids = true;       // Axes, and levels in sections and elevations
    bool hatch = true;       // Fills what is cut
    bool imperial = false;
    bool demolished = false; // Shows parts that are torn down
};

struct ViewLine {
    enum class Style { Cut,    // Around what is cut
                       Seen,   // Behind it
                       Above,  // Over the cut
                       Axis,   // Grid lines and levels
                       Fine }; // Symbols, layers, frames
    std::string part;
    Point2 from{};
    Point2 to{};
    Style style = Style::Seen;
};

/// Counterclockwise, in radians
struct ViewArc {
    std::string part;
    Point2 center{};
    double radius = 0.0;
    double start = 0.0;
    double sweep = 0.0;
};

struct ViewText {
    enum class Frame { None,
                       Circle,
                       Box };
    std::string part;
    Point2 at{}; // Its middle
    std::vector<std::string> lines;
    double height = 2.5; // On the paper, in mm
    Frame frame = Frame::None;
};

/// A cut face of one material
struct ViewArea {
    std::string part;
    std::string material;
    std::vector<Loop> loops;
};

/// A line that dimensions hold on to. Its name stays the same when the part moves or changes its size.
struct ViewHold {
    std::string part;
    std::string name; // Such as "left", "right", "start" and "end" of a wall
    Point2 from{};
    Point2 to{};
};
inline constexpr const char* kGridPart = "grid";   // The part of the holds of axes. Their name is the one of the axis.
inline constexpr const char* kLevelPart = "level"; // The same for levels, with their ID

struct BuildingPicture {
    std::vector<ViewLine> lines;
    std::vector<ViewArc> arcs;
    std::vector<ViewText> texts;
    std::vector<ViewArea> areas;
    std::vector<ViewHold> holds;
    Point2 low{}; // Around the parts of the building, without axes and texts
    Point2 high{};
    std::string error; // Why there is nothing to see
};

[[nodiscard]] BuildingPicture PictureOf(const IfcDocument& building, const ViewOfBuilding& view);

/// How far the names of the levels go beyond the right side of an elevation or a section at 1 to `scale`, in mm on the paper
[[nodiscard]] double LevelNamesReach(const IfcDocument& building, double scale, bool imperial);

} // namespace spark3d::bim
