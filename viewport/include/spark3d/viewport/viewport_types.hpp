#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <array>
#include <string>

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

struct SelectionInfo {
    SelectionKind kind = SelectionKind::None;
    std::string bodyId;
    std::string subId;     // Stable face/edge string ID (e.g. "body_1/face/0")
    int occtIndex = -1;    // 0-based TopExp index
    std::string label;

    friend bool operator==(const SelectionInfo&, const SelectionInfo&) = default;
};

enum class DisplayMode {
    ShadedWithEdges,
    Shaded,
    Wireframe,
};

} // namespace spark3d::viewport
