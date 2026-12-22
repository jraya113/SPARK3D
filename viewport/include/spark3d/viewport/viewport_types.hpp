#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <array>
#include <cstdint>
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
};

/// A surface with a color for every triangle, to draw over a body.
struct Painting {
    std::vector<std::array<float, 3>> points;
    std::vector<std::array<std::uint32_t, 3>> triangles;
    std::vector<std::array<std::uint8_t, 3>> colors; // By triangle: red, green, blue
};

struct SelectionInfo {
    SelectionKind kind = SelectionKind::None;
    std::string bodyId;
    std::string subId;     // Stable face/edge string ID (e.g. "body_1/face/0")
    int occtIndex = -1;    // 0-based TopExp index
    std::string label;

    friend bool operator==(const SelectionInfo&, const SelectionInfo&) = default;
};

/// What a click or the pointer can pick.
enum class SelectionFilter {
    FacesAndEdges,
    Faces,
    Edges,
    Bodies,
};

/// What dragging with the left mouse button does in MouseStyle::Cad.
enum class NavigationTool {
    None, // Clicks select
    Pan,
    Zoom,
    Orbit,
    ZoomWindow,
};

enum class MouseStyle {
    Orbit, // The left button orbits. For touch screens.
    Cad,   // The left button selects, the middle button pans, and orbits with Shift.
};

enum class DisplayMode {
    ShadedWithEdges,
    Shaded,
    Wireframe,
};

} // namespace spark3d::viewport
