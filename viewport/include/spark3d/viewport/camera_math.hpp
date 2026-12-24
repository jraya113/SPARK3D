#pragma once

#include "spark3d/viewport/viewport_types.hpp"

#include <optional>
#include <vector>

namespace spark3d::viewport {

/// A place in a view, measured from its top left corner.
struct ScreenPoint {
    double x = 0.0;
    double y = 0.0;
};

/// The directions of a camera in the model, each of length 1.
struct CameraAxes {
    kernel::Vec3 right{};
    kernel::Vec3 up{};
    kernel::Vec3 forward{};
};

[[nodiscard]] CameraAxes AxesOf(const CameraState& camera);

/// Where a point of the model shows up in a view of this size. Empty when it is behind the camera.
[[nodiscard]] std::optional<ScreenPoint> ProjectToScreen(
    const CameraState& camera, double width, double height, const kernel::Vec3& point);

/// How much of the model one unit of the screen covers at the depth of `point`. Zero when the
/// point is behind the camera.
[[nodiscard]] double ModelPerPixel(const CameraState& camera, double height, const kernel::Vec3& point);

/// The camera turned to look straight at `plane`, with `visibleHeight` of the model in view.
[[nodiscard]] CameraState LookAt(
    const CameraState& camera, const kernel::Plane3& plane, double visibleHeight);

// --- Turning the camera to a direction. `direction` points from the model towards the camera. ---

[[nodiscard]] kernel::Vec3 DirectionToCamera(const CameraState& camera);

/// The camera moved to look at `center` from the side that `direction` points to, as far away as
/// before. `up` is the direction that shows up on the screen; it need not be exactly across.
[[nodiscard]] CameraState FacingCamera(
    const CameraState& camera, const kernel::Vec3& center, const kernel::Vec3& direction, const kernel::Vec3& up);

/// Like FacingCamera, but `pivot` stays where it is on the screen.
[[nodiscard]] CameraState TurnedCamera(
    const CameraState& camera, const kernel::Vec3& pivot, const kernel::Vec3& direction, const kernel::Vec3& up);

/// The camera moved around an axis through `pivot`, in radians.
[[nodiscard]] CameraState OrbitedCamera(
    const CameraState& camera, const kernel::Vec3& pivot, const kernel::Vec3& axis, double angle);

/// The camera moved around the vertical axis through its focal point, and up or
/// down by an angle that ends right above and right below. The vertical axis
/// always points up on the screen.
[[nodiscard]] CameraState UprightCamera(const CameraState &camera,
                                        double azimuthDegrees,
                                        double elevationDegrees);

/// The camera moved along its line of sight until a ball of this size around its focal point
/// fills the view.
[[nodiscard]] CameraState FramingCamera(const CameraState& camera, double radius);

/// The camera with or without perspective, showing the focal point at the same size.
[[nodiscard]] CameraState WithPerspective(const CameraState& camera, bool on);

/// A step on the way from one camera to another, with `t` from 0 to 1. It turns around the model
/// instead of cutting through it.
[[nodiscard]] CameraState CameraBetween(const CameraState& from, const CameraState& to, double t);

/// The camera moved without turning, so that these points fill `share` of a view with this ratio of
/// width to height. It stays in front of all of them. Without points, it does not move.
[[nodiscard]] CameraState FittingCamera(
    const CameraState& camera, const std::vector<kernel::Vec3>& points, double aspect, double share);

/// Where the line of sight through a place in the view meets a plane. Empty when that is behind the
/// camera, or when the plane is seen so much from the side that the place is not certain.
[[nodiscard]] std::optional<kernel::Vec3> PointOnPlane(
    const CameraState& camera, double width, double height, const ScreenPoint& at, const kernel::Plane3& plane);

// --- View cube ---

/// How the view cube sits on the model: where its right side, its back and its top face.
struct CubeFrame {
    kernel::Vec3 right{1.0, 0.0, 0.0};
    kernel::Vec3 back{0.0, 1.0, 0.0};
    kernel::Vec3 up{0.0, 0.0, 1.0};
};

[[nodiscard]] bool SameFrame(const CubeFrame& a, const CubeFrame& b);

/// A side, edge or corner of the view cube. Each value is -1, 0 or 1 along the axes of the frame,
/// so the front is {0, -1, 0} and the corner between front, right and top is {1, -1, 1}.
struct CubeZone {
    int x = 0;
    int y = 0;
    int z = 0;

    [[nodiscard]] bool IsNone() const noexcept { return x == 0 && y == 0 && z == 0; }
    [[nodiscard]] bool IsFace() const noexcept { return x * x + y * y + z * z == 1; }
    friend bool operator==(const CubeZone&, const CubeZone&) = default;
};

[[nodiscard]] kernel::Vec3 DirectionOf(const CubeZone& zone, const CubeFrame& frame);

struct NearestZone {
    CubeZone zone{};
    double angle = 0.0; // Between the view and the zone, in radians
};
[[nodiscard]] NearestZone FindNearestZone(const kernel::Vec3& direction, const CubeFrame& frame);

/// The side of the cube that the camera looks at squarely, or none.
[[nodiscard]] CubeZone FaceInView(const CameraState& camera, const CubeFrame& frame);

/// Which way is up after a turn to `direction`: the axis of the cube that needs the least roll.
/// With `upright`, the top of the model is up whenever it can be seen from the side.
[[nodiscard]] kernel::Vec3 UpAfterTurn(
    const CameraState& camera, const kernel::Vec3& direction, const CubeFrame& frame, bool upright);

/// The frame whose front, or top, is what the camera shows now. Directions that are almost along
/// an axis of the model are set exactly along it.
[[nodiscard]] CubeFrame FrameWithFront(const CameraState& camera);
[[nodiscard]] CubeFrame FrameWithTop(const CameraState& camera);

} // namespace spark3d::viewport
