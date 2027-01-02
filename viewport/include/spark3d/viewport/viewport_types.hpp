#pragma once

#include "spark3d/kernel/decal_place.hpp"
#include "spark3d/kernel/kernel_types.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <memory>
#include <string>
#include <vector>

namespace spark3d::viewport {

struct CameraState {
    std::array<double, 3> position{180.0, -180.0, 140.0};
    std::array<double, 3> focalPoint{0.0, 0.0, 0.0};
    std::array<double, 3> viewUp{0.0, 0.0, 1.0};
    double parallelScale = 100.0;
    double viewAngle = 30.0;
    bool parallelProjection = false;

    friend bool operator==(const CameraState&, const CameraState&) = default;
};

/// Points of a 3D scanner, to draw beside the model. They are not copied.
struct PointCloudGeometry {
    std::shared_ptr<const std::vector<std::array<float, 3>>> points;
    std::shared_ptr<const std::vector<std::array<std::uint8_t, 3>>> colors; // One for each point, or none
    double scale = 1.0; // Of the points, before `place` moves them
    kernel::Plane3 place{{0.0, 0.0, 0.0}, {0.0, 0.0, 1.0}, {1.0, 0.0, 0.0}};
    double pointSize = 2.0; // Pixels
};

/// Something in a color of its own that is not a body, such as a wall of a building. Lengths in mm.
struct ColoredPart {
    std::string id;
    std::vector<std::array<float, 3>> points;
    std::vector<std::array<std::uint32_t, 3>> triangles;
    std::array<std::uint8_t, 3> color{};
    double opacity = 1.0;
};

using ColoredPartList = std::vector<std::shared_ptr<const ColoredPart>>;

/// They are not copied. Another selection of the same parts is quick to show, and so is a list with mostly the same
/// objects as the last one.
struct ColoredParts {
    std::shared_ptr<const ColoredPartList> parts;
    std::vector<std::string> selected; // Their IDs
};

enum class StandardView {
    Front,
    Back,
    Left,
    Right,
    Top,
    Bottom,
    Isometric,
};

enum class SelectionKind {
    None,
    Body,
    Face,
    Edge,
    Area, // Of a sketch. `bodyId` is the ID of the sketch, and `occtIndex` the number of the area
    Vertex, // A corner point of a body. `occtIndex` counts the corners of the body, and `subId` is "vertex/<index>"
    Sketch, // A finished sketch that is drawn in the 3D view. `bodyId` is the ID of its feature
    Datum,  // A plane, axis or point that a command asked for. The view itself never selects one as an item
};

/// 8 bits each of red, green, blue and opacity per pixel, from the top left.
struct DecalImage {
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> rgba;
};

/// A picture on faces of a body.
struct DecalLook {
    kernel::DecalPlace place{};
    double opacity = 1.0;
    std::vector<int> faces; // By index in the body
    std::shared_ptr<const DecalImage> image;

    bool operator==(const DecalLook&) const = default;
};

/// What a painting can mirror. It stands still in the model while the view turns.
enum class Surroundings { None, Studio, Landscape };

/// A surface to draw over a body. It has a color for every triangle or for every point, stripes, or
/// it mirrors its surroundings.
struct Painting {
    std::vector<std::array<float, 3>> points;
    std::vector<std::array<std::uint32_t, 3>> triangles;
    std::vector<std::array<std::uint8_t, 3>> colors; // By triangle: red, green, blue
    std::vector<std::array<std::uint8_t, 3>> pointColors{}; // Blend into each other between the points
    std::vector<std::array<float, 3>> normals{}; // By point, for smooth shading. Stripes need them
    /// Black and white stripes, like the reflection of a wall of lamps. They move with the view.
    /// This many from one side of the view to the other, or 0 for none.
    double stripes = 0.0;
    bool uprightStripes = false;
    Surroundings mirrors = Surroundings::None; // Needs normals
    double turnDegrees = 0.0;                  // Of the surroundings, around Z
};

/// Something that is drawn instead of the bodies and can move, such as a sheet that unfolds. It looks
/// like the body that it stands for. Everything below counts in `points`.
struct StandIn {
    std::string bodyId;
    std::vector<std::array<float, 3>> points;
    std::vector<std::array<float, 3>> normals; // By point
    std::vector<std::array<std::uint32_t, 3>> triangles;
    std::vector<std::vector<std::uint32_t>> edges;
    struct Mark {
        std::uint32_t from = 0;
        std::uint32_t to = 0;
        std::array<std::uint8_t, 3> color{};
        bool strong = false;
    };
    std::vector<Mark> marks; // Lines in a color of their own
};

struct SelectionInfo {
    SelectionKind kind = SelectionKind::None;
    std::string bodyId;
    std::string subId;     // Stable face/edge string ID (e.g. "body_1/face/0")
    int occtIndex = -1;    // 0-based TopExp index
    std::string label;

    friend bool operator==(const SelectionInfo&, const SelectionInfo&) = default;
};

/// Points and lines that a command draws over the model, such as those of a 3D sketch.
struct Guides {
    std::vector<kernel::Vec3> points;
    std::vector<kernel::Vec3> chosenPoints;
    std::vector<std::vector<kernel::Vec3>> chosenLines;
    std::vector<std::vector<kernel::Vec3>> helperLines;
};

/// What a click or the pointer can pick.
enum class SelectionFilter {
    FacesAndEdges,
    Faces,
    Edges,
    Bodies,
    Areas, // Those of ModelScene::SetAreas, also through the model
    AreasAndFaces,
    Vertices,   // Corner points of bodies
    Sketches,   // Finished sketches, by their lines
    Everything, // The smallest target wins: a corner, then an edge, then a line of a sketch, then a face
};

/// What dragging with the left mouse button does in MouseStyle::Cad.
enum class NavigationTool {
    None, // Clicks select
    Pan,
    Zoom,
    Orbit,
    ZoomWindow,
    ConstrainedOrbit, // Keeps the model upright
};

enum class MouseStyle {
    Orbit, // The left button orbits. For touch screens.
    Cad,   // The left button selects, the middle button pans, and orbits with Shift.
};

/// How the bodies are drawn. The same visual styles as in Autodesk Inventor.
enum class DisplayMode {
    ShadedWithEdges,
    Shaded,
    Wireframe, // Every edge in one color, also those behind the body
    Realistic,
    ShadedWithHiddenEdges,    // Edges behind the body are dashed
    WireframeWithHiddenEdges, // The same without faces
    WireframeVisibleEdges,
    Monochrome,
    Watercolor,         // Paint on paper
    SketchIllustration, // Pencil on paper
    TechnicalIllustration,
};

/// Cuts the picture of the model open. This only changes the picture.
struct SectionView {
    enum class Kind {
        Half,         // Cut at the first plane
        Quarter,      // Only a quarter stays
        ThreeQuarter, // Only a quarter is left out
    };
    Kind kind = Kind::Half;
    kernel::Plane3 first{}; // The normal points to the side that is cut away
    std::optional<kernel::Plane3> second{}; // Not for Half

    [[nodiscard]] bool HasTwoPlanes() const noexcept { return kind != Kind::Half && second.has_value(); }
};

/// What to drag a section plane with.
enum class SectionGrip {
    None,
    Move,
    TurnAlong,  // Around the X direction of the plane
    TurnAcross, // Around its Y direction
};

/// Kinds of things that are left out of the picture, whatever is set for each one of them.
struct ObjectVisibility {
    bool originPlanes = true;
    bool originAxes = true;
    bool originPoint = true;
    bool workPlanes = true;
    bool sketches = true;
    bool annotations = true; // Sizes, tolerances and notes on the model
    bool welds = true;       // Weld symbols and their beads
    bool surfaces = true;    // Bodies without a volume

    friend bool operator==(const ObjectVisibility&, const ObjectVisibility&) = default;
};

/// The floor below the model and the shadows. None of them show in the wireframe styles, except the
/// floor itself.
struct GroundAndShadows {
    bool ground = false; // A plane with a grid. Out of the picture when seen from below
    bool reflections = false; // The model mirrored in that plane
    bool groundShadow = false; // Also without the plane
    bool objectShadows = false; // That the bodies throw on each other
    bool ambientShadows = false; // Darker corners and cavities

    friend bool operator==(const GroundAndShadows&, const GroundAndShadows&) = default;
};

/// Colors that have to stand out from the background, red, green and blue from 0 to 1.
struct SceneInks {
    using Ink = std::array<double, 3>;
    Ink sketch{0.15, 0.39, 0.92};  // Finished sketches
    Ink drawing{0.08, 0.40, 0.85}; // What is being drawn
    Ink chosen{0.0, 0.47, 0.84};   // Selected planes, axes and points
    Ink axisX{0.83, 0.13, 0.13};
    Ink axisY{0.10, 0.55, 0.15};
    Ink axisZ{0.12, 0.30, 0.85};
    Ink cornerZ{0.0, 0.0, 1.0}; // Of the small axes in the corner of the view
    Ink annotation{0.05, 0.16, 0.42};
};

} // namespace spark3d::viewport
