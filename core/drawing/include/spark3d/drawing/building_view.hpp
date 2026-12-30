#pragma once

#include "spark3d/drawing/paper.hpp"

#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

/// Views of the building of a document: plans, ceilings, sections and elevations. Who knows buildings draws them, see
/// BuildingPainter, and this module only keeps and shows them.
namespace spark3d::drawing {

struct View;
struct Sheet;
struct ViewGeometry;
struct Frame;
struct SheetGraphics;

/// What a base view shows of a building, in millimeters. The view itself has the scale and the place.
struct BuildingView {
    enum class Kind { Plan,
                      Ceiling,
                      Section,
                      Elevation };
    Kind kind = Kind::Plan;
    std::string level;         // Of a plan or a ceiling
    double cutHeight = 1200.0; // Above it
    Vec3 at{};                 // Sections: a place on the plane
    double direction = 90.0;   // Sections and elevations: where one looks, in degrees counterclockwise from x
    double depth = 0.0;        // Sections: how far one sees, or 0 for everything
    bool rooms = true;
    bool marks = true;
    bool axes = true;
    bool hatch = true;
    bool site = false; // The ground and the property line
    /// Parts that were there, are torn down or are new
    enum class Phase { After, // When all is done
                       Before,
                       Demolition, // As before, with dashed lines for what is torn down
                       Everything };
    Phase phase = Phase::After;
};

/// A text that belongs to the view and has its size on the paper
struct BuildingLabel {
    enum class Outline { None,
                         Circle,
                         Box };
    std::string body;
    Vec2 at{}; // Its middle, in the coordinates of the view
    std::vector<std::string> lines;
    double height = 2.5;
    Outline outline = Outline::None;
};

struct BuildingPainter {
    /// Works out a view for this scale. It can run on another thread.
    std::function<ViewGeometry(const BuildingView& view, double scale)> draw;
    /// The two corners of a box around the building, or nothing as long as they are not known.
    std::function<std::optional<std::pair<Vec3, Vec3>>()> bounds;
};

/// How such a view lies in the model
[[nodiscard]] Frame FrameOf(const BuildingView& view);
/// Views with the same text show the same.
[[nodiscard]] std::string KeyOf(const BuildingView& view, double scale);
/// Whether the view, or the one that it is a detail of, shows a building
[[nodiscard]] bool ShowsBuilding(const Sheet& sheet, const View& view);

/// Half the width and the height of a label with its outline, in mm on the paper
[[nodiscard]] Vec2 HalfSizeOf(const BuildingLabel& label);
/// What stands for a view until it is finished
[[nodiscard]] ViewGeometry UnfinishedBuilding(const BuildingPainter& painter, const BuildingView& view);
void DrawLabels(const View& view, const ViewGeometry& geometry, SheetGraphics& out);

} // namespace spark3d::drawing
