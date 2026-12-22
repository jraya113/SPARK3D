#pragma once

#include "spark3d/viewport/camera_math.hpp"

#include <optional>
#include <string>

namespace spark3d::ui::desktop {

/// How depth is shown.
enum class Projection {
    Orthographic,
    Perspective,
    PerspectiveOrthoFaces, // Perspective, except when looking squarely at a side of the view cube
};

enum class CubeCorner {
    TopRight,
    BottomRight,
    TopLeft,
    BottomLeft,
};

enum class CubeSize {
    Tiny,
    Small,
    Normal,
    Large,
};

/// What the user has chosen for the view cube and for turning the view. The same for all documents.
struct ViewOptions {
    bool showCube = true;
    CubeCorner corner = CubeCorner::TopRight;
    CubeSize size = CubeSize::Normal;
    int inactiveOpacity = 70; // In percent, while the mouse is somewhere else
    bool snap = true;         // A drag that ends close to a side, edge or corner goes there
    bool fit = true;          // A click on the cube also fits the model in the view
    bool animate = true;
    bool upright = true;
    bool yIsUp = false; // In new documents
    Projection projection = Projection::Perspective;

    friend bool operator==(const ViewOptions&, const ViewOptions&) = default;
};

[[nodiscard]] ViewOptions LoadViewOptions();
void SaveViewOptions(const ViewOptions& options);

/// The part of the view that a document keeps.
struct DocumentView {
    viewport::CubeFrame frame{};
    std::optional<viewport::CameraState> home; // Without one, home is a corner of the cube.
    bool homeFits = true;                      // Home shows the whole model, from the saved side
    bool compass = false;
    double north = 0.0; // Degrees that north is turned clockwise from the back of the cube, seen from above

    friend bool operator==(const DocumentView& a, const DocumentView& b) {
        return viewport::SameFrame(a.frame, b.frame) && a.home == b.home && a.homeFits == b.homeFits &&
               a.compass == b.compass && a.north == b.north;
    }
};

[[nodiscard]] DocumentView NewDocumentView(const ViewOptions& options);
[[nodiscard]] std::string Serialize(const DocumentView& view);
/// Leaves out what cannot be used.
[[nodiscard]] DocumentView ParseDocumentView(const std::string& text);

} // namespace spark3d::ui::desktop
