#include "spark3d/viewport/camera_math.hpp"

#include <algorithm>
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

} // namespace spark3d::viewport
