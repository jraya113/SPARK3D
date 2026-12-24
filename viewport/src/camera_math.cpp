#include "spark3d/viewport/camera_math.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace spark3d::viewport {

namespace {

using kernel::Vec3;

Vec3 ToVec(const std::array<double, 3>& a) {
    return {a[0], a[1], a[2]};
}

Vec3 Minus(const Vec3& a, const Vec3& b) {
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}

double Dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

Vec3 Cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

Vec3 Unit(const Vec3& a) {
    const double length = std::max(std::sqrt(Dot(a, a)), 1.0e-12);
    return {a.x / length, a.y / length, a.z / length};
}

Vec3 Plus(const Vec3& a, const Vec3& b) {
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}

Vec3 Times(const Vec3& a, double factor) {
    return {a.x * factor, a.y * factor, a.z * factor};
}

double Length(const Vec3& a) {
    return std::sqrt(Dot(a, a));
}

std::array<double, 3> ToArray(const Vec3& a) {
    return {a.x, a.y, a.z};
}

double AngleBetween(const Vec3& a, const Vec3& b) {
    return std::atan2(Length(Cross(a, b)), Dot(a, b));
}

/// `v` turned around `axis`, which has length 1.
Vec3 Rotated(const Vec3& v, const Vec3& axis, double angle) {
    const double c = std::cos(angle);
    return Plus(Plus(Times(v, c), Times(Cross(axis, v), std::sin(angle))), Times(axis, Dot(axis, v) * (1.0 - c)));
}

/// Any direction across `v`.
Vec3 Across(const Vec3& v) {
    return Unit(Cross(v, std::abs(v.z) < 0.9 ? Vec3{0.0, 0.0, 1.0} : Vec3{0.0, 1.0, 0.0}));
}

/// `up` made perpendicular to `direction`. Falls back to some direction across when they are parallel.
Vec3 UpAcross(const Vec3& up, const Vec3& direction) {
    const Vec3 across = Minus(up, Times(direction, Dot(up, direction)));
    return Length(across) > 1.0e-6 ? Unit(across) : Across(direction);
}

struct Turn {
    Vec3 axis{0.0, 0.0, 1.0};
    double angle = 0.0;
};

/// The single turn that takes the axes of one camera to those of another.
Turn TurnBetween(const CameraAxes& from, const CameraAxes& to) {
    const std::array<Vec3, 3> a{from.right, from.up, from.forward};
    const std::array<Vec3, 3> b{to.right, to.up, to.forward};
    // Sum of the cross products is 2 sin(angle) axis, and the sum of the dot products 1 + 2 cos(angle).
    Vec3 cross{};
    double trace = 0.0;
    for (std::size_t i = 0; i < 3; ++i) {
        cross = Plus(cross, Cross(a[i], b[i]));
        trace += Dot(a[i], b[i]);
    }
    const double sine = 0.5 * Length(cross);
    const double angle = std::atan2(sine, 0.5 * (trace - 1.0));
    if (sine > 1.0e-6) {
        return {Unit(cross), angle};
    }
    if (trace > 0.0) {
        return {};
    }
    // Half a turn: each axis plus its image lies along the axis of the turn, or is zero.
    Vec3 axis{};
    for (std::size_t i = 0; i < 3; ++i) {
        const Vec3 sum = Plus(a[i], b[i]);
        if (Length(sum) > Length(axis)) {
            axis = sum;
        }
    }
    return {Unit(axis), std::numbers::pi};
}

/// `v` set exactly along an axis of the model when it is less than half a degree away from it.
Vec3 Straightened(const Vec3& v) {
    constexpr double kCloseEnough = 0.99996;
    for (const Vec3& axis : {Vec3{1, 0, 0}, Vec3{0, 1, 0}, Vec3{0, 0, 1}}) {
        if (std::abs(Dot(v, axis)) > kCloseEnough) {
            return Times(axis, Dot(v, axis) > 0.0 ? 1.0 : -1.0);
        }
    }
    return v;
}

double HalfAngleTangent(const CameraState& camera) {
    return std::tan(camera.viewAngle * std::numbers::pi / 360.0);
}

} // namespace

CameraAxes AxesOf(const CameraState& camera) {
    CameraAxes axes;
    axes.forward = Unit(Minus(ToVec(camera.focalPoint), ToVec(camera.position)));
    axes.right = Unit(Cross(axes.forward, ToVec(camera.viewUp)));
    axes.up = Cross(axes.right, axes.forward);
    return axes;
}

double ModelPerPixel(const CameraState& camera, double height, const kernel::Vec3& point) {
    if (height <= 0.0) {
        return 0.0;
    }
    if (camera.parallelProjection) {
        return 2.0 * camera.parallelScale / height;
    }
    const double depth = Dot(Minus(point, ToVec(camera.position)), AxesOf(camera).forward);
    return depth > 1.0e-9 ? 2.0 * depth * HalfAngleTangent(camera) / height : 0.0;
}

std::optional<ScreenPoint> ProjectToScreen(
    const CameraState& camera, double width, double height, const kernel::Vec3& point) {
    const double scale = ModelPerPixel(camera, height, point);
    if (scale <= 0.0) {
        return std::nullopt;
    }
    const CameraAxes axes = AxesOf(camera);
    const Vec3 offset = Minus(point, ToVec(camera.position));
    return ScreenPoint{0.5 * width + Dot(offset, axes.right) / scale,
                       0.5 * height - Dot(offset, axes.up) / scale};
}

CameraState LookAt(const CameraState& camera, const kernel::Plane3& plane, double visibleHeight) {
    CameraState out = camera;
    const Vec3 normal = Unit(plane.normal);
    const double distance = 0.5 * visibleHeight / HalfAngleTangent(camera);
    const Vec3 up = Cross(normal, Unit(plane.xDir));
    out.focalPoint = {plane.origin.x, plane.origin.y, plane.origin.z};
    out.position = {plane.origin.x + distance * normal.x, plane.origin.y + distance * normal.y,
                    plane.origin.z + distance * normal.z};
    out.viewUp = {up.x, up.y, up.z};
    out.parallelScale = 0.5 * visibleHeight;
    return out;
}

Vec3 DirectionToCamera(const CameraState& camera) {
    return Times(AxesOf(camera).forward, -1.0);
}

CameraState FacingCamera(const CameraState& camera, const Vec3& center, const Vec3& direction, const Vec3& up) {
    CameraState out = camera;
    const Vec3 towards = Unit(direction);
    const double distance = Length(Minus(ToVec(camera.position), ToVec(camera.focalPoint)));
    out.focalPoint = ToArray(center);
    out.position = ToArray(Plus(center, Times(towards, distance)));
    out.viewUp = ToArray(UpAcross(up, towards));
    return out;
}

CameraState TurnedCamera(const CameraState& camera, const Vec3& pivot, const Vec3& direction, const Vec3& up) {
    CameraState out = FacingCamera(camera, ToVec(camera.focalPoint), direction, up);
    const Turn turn = TurnBetween(AxesOf(camera), AxesOf(out));
    const Vec3 focal = Plus(pivot, Rotated(Minus(ToVec(camera.focalPoint), pivot), turn.axis, turn.angle));
    return FacingCamera(out, focal, direction, up);
}

CameraState OrbitedCamera(const CameraState& camera, const Vec3& pivot, const Vec3& axis, double angle) {
    const Vec3 around = Unit(axis);
    const auto moved = [&](const std::array<double, 3>& point) {
        return ToArray(Plus(pivot, Rotated(Minus(ToVec(point), pivot), around, angle)));
    };
    CameraState out = camera;
    out.position = moved(camera.position);
    out.focalPoint = moved(camera.focalPoint);
    out.viewUp = ToArray(Rotated(AxesOf(camera).up, around, angle));
    return out;
}

CameraState UprightCamera(const CameraState &camera, double azimuthDegrees,
                          double elevationDegrees) {
  constexpr double kRadians = std::numbers::pi / 180.0;
  constexpr double kLevel = 1.0e-6;
  const Vec3 side = DirectionToCamera(camera);
  const Vec3 up = AxesOf(camera).up;
  double around = std::atan2(side.y, side.x);
  if (std::hypot(side.x, side.y) < kLevel) { // From right above or below, only
                                             // the top of the screen tells it.
    around = side.z > 0.0 ? std::atan2(-up.y, -up.x) : std::atan2(up.y, up.x);
  }
  around += azimuthDegrees * kRadians;
  const double high = std::clamp(
      std::asin(std::clamp(side.z, -1.0, 1.0)) + elevationDegrees * kRadians,
      -0.5 * std::numbers::pi, 0.5 * std::numbers::pi);
  const Vec3 direction{std::cos(high) * std::cos(around),
                       std::cos(high) * std::sin(around), std::sin(high)};
  const Vec3 top{-std::sin(high) * std::cos(around),
                 -std::sin(high) * std::sin(around), std::cos(high)};
  return FacingCamera(camera, ToVec(camera.focalPoint), direction, top);
}

CameraState FramingCamera(const CameraState& camera, double radius) {
    if (radius <= 0.0) {
        return camera;
    }
    CameraState out = camera;
    const double distance = radius / std::sin(camera.viewAngle * std::numbers::pi / 360.0);
    out.position = ToArray(Plus(ToVec(camera.focalPoint), Times(DirectionToCamera(camera), distance)));
    out.parallelScale = radius;
    return out;
}

CameraState FittingCamera(const CameraState& camera, const std::vector<Vec3>& points, double aspect, double share) {
    if (points.empty() || aspect <= 0.0 || share <= 0.0) {
        return camera;
    }
    const CameraAxes axes = AxesOf(camera);
    const Vec3 focal = ToVec(camera.focalPoint);
    // Right, up and towards the camera, as seen from the focal point
    const auto seen = [&](const Vec3& point) {
        const Vec3 offset = Minus(point, focal);
        return Vec3{Dot(offset, axes.right), Dot(offset, axes.up), -Dot(offset, axes.forward)};
    };
    Vec3 low = seen(points.front());
    Vec3 high = low;
    for (const Vec3& point : points) {
        const Vec3 p = seen(point);
        low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
        high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
    }
    const Vec3 middle = Times(Plus(low, high), 0.5);
    constexpr double kSmallest = 0.5; // Half a millimetre, for a single point
    const double tangent = HalfAngleTangent(camera);

    CameraState out = camera;
    out.parallelScale = std::max({high.y - middle.y, (high.x - middle.x) / aspect, kSmallest}) / share;
    double distance = std::max(high.z, 0.0) + out.parallelScale / tangent;
    if (!camera.parallelProjection) {
        // What is closer looks larger.
        distance = kSmallest / (share * tangent);
        for (const Vec3& point : points) {
            const Vec3 p = seen(point);
            const double half = std::max({std::abs(p.y - middle.y), std::abs(p.x - middle.x) / aspect, kSmallest});
            distance = std::max(distance, p.z + half / (share * tangent));
        }
    }
    const Vec3 center = Plus(focal, Plus(Times(axes.right, middle.x), Times(axes.up, middle.y)));
    out.focalPoint = ToArray(center);
    out.position = ToArray(Minus(center, Times(axes.forward, distance)));
    return out;
}

std::optional<Vec3> PointOnPlane(
    const CameraState& camera, double width, double height, const ScreenPoint& at, const kernel::Plane3& plane) {
    if (width <= 0.0 || height <= 0.0) {
        return std::nullopt;
    }
    const CameraAxes axes = AxesOf(camera);
    const double half = camera.parallelProjection ? camera.parallelScale : HalfAngleTangent(camera);
    const Vec3 aside = Plus(Times(axes.right, (2.0 * at.x - width) / height * half),
                            Times(axes.up, (1.0 - 2.0 * at.y / height) * half));
    const Vec3 eye = ToVec(camera.position);
    const Vec3 start = camera.parallelProjection ? Plus(eye, aside) : eye;
    const Vec3 ray = camera.parallelProjection ? axes.forward : Unit(Plus(axes.forward, aside));
    constexpr double kFlattest = 0.05; // About three degrees
    const Vec3 normal = Unit(plane.normal);
    const double slope = Dot(ray, normal);
    if (std::abs(slope) < kFlattest) {
        return std::nullopt;
    }
    const double along = Dot(Minus(plane.origin, start), normal) / slope;
    if (along <= 0.0 && !camera.parallelProjection) {
        return std::nullopt;
    }
    return Plus(start, Times(ray, along));
}

CameraState WithPerspective(const CameraState& camera, bool on) {
    if (camera.parallelProjection != on) {
        return camera;
    }
    CameraState out = camera;
    out.parallelProjection = !on;
    if (on) {
        const double distance = camera.parallelScale / HalfAngleTangent(camera);
        out.position = ToArray(Plus(ToVec(camera.focalPoint), Times(DirectionToCamera(camera), distance)));
    } else {
        out.parallelScale =
            Length(Minus(ToVec(camera.position), ToVec(camera.focalPoint))) * HalfAngleTangent(camera);
    }
    return out;
}

CameraState CameraBetween(const CameraState& from, const CameraState& to, double t) {
    if (t >= 1.0) {
        return to;
    }
    const auto mixed = [t](double a, double b) {
        return a > 0.0 && b > 0.0 ? a * std::pow(b / a, t) : a + (b - a) * t;
    };
    const CameraAxes axes = AxesOf(from);
    const Turn turn = TurnBetween(axes, AxesOf(to));
    const Vec3 focal = Plus(ToVec(from.focalPoint),
                            Times(Minus(ToVec(to.focalPoint), ToVec(from.focalPoint)), t));
    const double distance = mixed(Length(Minus(ToVec(from.position), ToVec(from.focalPoint))),
                                  Length(Minus(ToVec(to.position), ToVec(to.focalPoint))));
    CameraState out = from;
    out.focalPoint = ToArray(focal);
    out.position = ToArray(Minus(focal, Times(Rotated(axes.forward, turn.axis, t * turn.angle), distance)));
    out.viewUp = ToArray(Rotated(axes.up, turn.axis, t * turn.angle));
    out.parallelScale = mixed(from.parallelScale, to.parallelScale);
    out.viewAngle = from.viewAngle + (to.viewAngle - from.viewAngle) * t;
    return out;
}

bool SameFrame(const CubeFrame& a, const CubeFrame& b) {
    constexpr double kTolerance = 1.0e-9;
    return Length(Minus(a.right, b.right)) < kTolerance && Length(Minus(a.back, b.back)) < kTolerance &&
           Length(Minus(a.up, b.up)) < kTolerance;
}

Vec3 DirectionOf(const CubeZone& zone, const CubeFrame& frame) {
    return Unit(Plus(Plus(Times(frame.right, zone.x), Times(frame.back, zone.y)), Times(frame.up, zone.z)));
}

NearestZone FindNearestZone(const Vec3& direction, const CubeFrame& frame) {
    NearestZone nearest{{}, 10.0};
    for (int x = -1; x <= 1; ++x) {
        for (int y = -1; y <= 1; ++y) {
            for (int z = -1; z <= 1; ++z) {
                const CubeZone zone{x, y, z};
                if (zone.IsNone()) {
                    continue;
                }
                if (const double angle = AngleBetween(direction, DirectionOf(zone, frame)); angle < nearest.angle) {
                    nearest = {zone, angle};
                }
            }
        }
    }
    return nearest;
}

CubeZone FaceInView(const CameraState& camera, const CubeFrame& frame) {
    constexpr double kSquare = 1.0e-3;
    const NearestZone nearest = FindNearestZone(DirectionToCamera(camera), frame);
    return nearest.zone.IsFace() && nearest.angle < kSquare ? nearest.zone : CubeZone{};
}

Vec3 UpAfterTurn(const CameraState& camera, const Vec3& direction, const CubeFrame& frame, bool upright) {
    const Vec3 towards = Unit(direction);
    if (upright && Length(Cross(frame.up, towards)) > 1.0e-3) {
        return UpAcross(frame.up, towards);
    }
    // Carry today's up along the shortest way to the new direction.
    const Vec3 from = DirectionToCamera(camera);
    const Vec3 across = Cross(from, towards);
    Vec3 carried = AxesOf(camera).up;
    if (Length(across) > 1.0e-6) {
        carried = Rotated(carried, Unit(across), AngleBetween(from, towards));
    }
    // From a corner, two axes are equally close. Then the front of the cube goes to the bottom of
    // the screen when it is seen from the top, and to the top when it is seen from below.
    const Vec3 preferred = Times(frame.back, Dot(towards, frame.up) >= 0.0 ? 1.0 : -1.0);
    Vec3 best = UpAcross(carried, towards);
    double most = -10.0;
    for (const Vec3& axis : {frame.right, frame.back, frame.up}) {
        for (const double sign : {1.0, -1.0}) {
            const Vec3 candidate = Times(axis, sign);
            if (Length(Cross(candidate, towards)) < 1.0e-3) {
                continue;
            }
            const Vec3 up = UpAcross(candidate, towards);
            const double score = Dot(up, carried) + 0.05 * Dot(candidate, preferred);
            if (score > most) {
                most = score;
                best = up;
            }
        }
    }
    return best;
}

CubeFrame FrameWithFront(const CameraState& camera) {
    const Vec3 back = Straightened(AxesOf(camera).forward);
    const Vec3 right = Unit(Cross(back, Straightened(UpAcross(AxesOf(camera).up, back))));
    return {right, back, Cross(right, back)};
}

CubeFrame FrameWithTop(const CameraState& camera) {
    const Vec3 up = Straightened(DirectionToCamera(camera));
    const Vec3 right = Unit(Cross(Straightened(UpAcross(AxesOf(camera).up, up)), up));
    return {right, Cross(up, right), up};
}

} // namespace spark3d::viewport
