#pragma once

// Small helpers that the features share. Only for the sources of this module.

#include "feature_operations.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace spark3d::document::support {

using kernel::Axis3;
using kernel::KernelAdapter;
using kernel::Plane3;
using kernel::Shape;
using kernel::Vec3;
using Outcome = kernel::Result<FeatureOutcome>;

inline constexpr double kTolerance = 1.0e-6;
inline constexpr double kDegrees = 180.0 / std::numbers::pi;

inline Vec3 operator+(const Vec3& a, const Vec3& b) {
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}
inline Vec3 operator-(const Vec3& a, const Vec3& b) {
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}
inline Vec3 operator*(const Vec3& v, double s) {
    return {v.x * s, v.y * s, v.z * s};
}
inline double Dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
inline Vec3 Cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline double Length(const Vec3& v) {
    return std::sqrt(Dot(v, v));
}
inline Vec3 UnitOr(const Vec3& v, const Vec3& fallback) {
    const double length = Length(v);
    return length > 1.0e-12 ? v * (1.0 / length) : fallback;
}
/// Some unit vector at a right angle to `v`.
inline Vec3 AnyPerpendicular(const Vec3& v) {
    return UnitOr(Cross(std::abs(v.z) < 0.9 ? Vec3{0, 0, 1} : Vec3{1, 0, 0}, v), {1, 0, 0});
}
inline double AngleBetweenDeg(const Vec3& a, const Vec3& b) {
    return std::atan2(Length(Cross(a, b)), Dot(a, b)) * kDegrees;
}

inline double Get(const FeatureNode& f, const char* name, double fallback) {
    const auto it = f.parameters.find(name);
    return it == f.parameters.end() ? fallback : it->second;
}
inline int GetInt(const FeatureNode& f, const char* name, int fallback) {
    return static_cast<int>(std::lround(Get(f, name, fallback)));
}

inline Outcome Fail(std::string message) {
    return Outcome::Failure(std::move(message));
}
inline Outcome Done(const kernel::Result<Shape>& shape,
             std::optional<kernel::TopologyHistory> history = std::nullopt) {
    return shape ? Outcome::Success({shape.value, {}, false, std::move(history), {}, {}, {}}) : Fail(shape.error);
}

inline int SolidCount(const Shape& shape) {
    return KernelAdapter::Validate(shape).solidCount;
}
inline double Volume(const Shape& shape) {
    const auto volume = KernelAdapter::ComputeVolume(shape);
    return volume ? volume.value : 0.0;
}
inline double Area(const Shape& shape) {
    const auto area = KernelAdapter::ComputeSurfaceArea(shape);
    return area ? area.value : 0.0;
}

inline const FaceRef* FindFace(const BodyView& body, std::string_view faceId) {
    if (!body.faces) {
        return nullptr;
    }
    const auto it = std::find_if(
        body.faces->begin(), body.faces->end(), [&](const FaceRef& f) { return f.id == faceId; });
    return it == body.faces->end() ? nullptr : &*it;
}

inline std::string BodyMissing(const std::string& id) {
    return id.empty() ? "Select a body first" : "Body not found: '" + id + "'";
}
inline std::string FaceMissing(const std::string& id) {
    return id.empty() ? "Select a face first" : "Face not found: '" + id + "'";
}

struct TargetFace {
    BodyView body;
    const FaceRef* face = nullptr;
    std::string error;
};
inline TargetFace FindTargetFace(const FeatureContext& context,
                          const std::string& bodyId,
                          const std::string& faceId,
                          bool mustBePlanar) {
    TargetFace out;
    out.body = context.findBody(bodyId);
    if (!out.body.shape) {
        out.error = BodyMissing(bodyId);
        return out;
    }
    out.face = FindFace(out.body, faceId);
    if (!out.face) {
        out.error = FaceMissing(faceId);
    } else if (mustBePlanar && out.face->info.surfaceType != kernel::FaceSurfaceType::Plane) {
        out.error = "Select a flat face";
        out.face = nullptr;
    }
    return out;
}

inline Vec3 PointOnFace(const FeatureNode& f, const Plane3& plane) {
    return plane.origin + plane.xDir * Get(f, param::kOffsetU, 0.0) +
           Cross(plane.normal, plane.xDir) * Get(f, param::kOffsetV, 0.0);
}

// --- Work features ---

inline Vec3 AxisDirection(int axis) {
    switch (static_cast<StandardAxis>(axis)) {
    case StandardAxis::X: return {1, 0, 0};
    case StandardAxis::Y: return {0, 1, 0};
    case StandardAxis::Z: break;
    }
    return {0, 0, 1};
}

inline Plane3 OriginPlane(int plane) {
    switch (static_cast<StandardPlane>(plane)) {
    case StandardPlane::YZ: return {{}, {1, 0, 0}, {0, 1, 0}};
    case StandardPlane::XZ: return {{}, {0, 1, 0}, {1, 0, 0}};
    case StandardPlane::XY:
    case StandardPlane::Free: break;
    }
    return {{}, {0, 0, 1}, {1, 0, 0}};
}

inline kernel::Result<Plane3> WorkPlaneOf(const FeatureNode& f, const FeatureContext& context) {
    Plane3 plane = OriginPlane(GetInt(f, param::kPlane, static_cast<int>(StandardPlane::XY)));
    if (!f.targetFaceId.empty()) {
        const auto target = FindTargetFace(context, f.targetBodyId, f.targetFaceId, true);
        if (!target.face) {
            return kernel::Result<Plane3>::Failure(target.error);
        }
        plane = PlaneOfFace(target.face->info);
    } else if (f.type == FeatureType::Sketch &&
               GetInt(f, param::kPlane, 0) == static_cast<int>(StandardPlane::Free)) {
        plane = f.plane;
        plane.normal = UnitOr(plane.normal, {0, 0, 1});
    }
    plane.origin = plane.origin + plane.normal * Get(f, param::kOffset, 0.0);
    return kernel::Result<Plane3>::Success(plane);
}

inline kernel::Result<Axis3> WorkAxisOf(const FeatureNode& f, const FeatureContext& context) {
    using Out = kernel::Result<Axis3>;
    if (!f.targetFaceId.empty()) {
        const auto target = FindTargetFace(context, f.targetBodyId, f.targetFaceId, false);
        if (!target.face) {
            return Out::Failure(target.error);
        }
        const auto cylinder =
            kernel::DescribeCylinderFace(*target.body.shape, target.face->currentIndex);
        return cylinder ? Out::Success(cylinder.value.axis)
                        : Out::Failure("Select a cylindrical face for the work axis");
    }
    return Out::Success(
        {{Get(f, param::kDx, 0.0), Get(f, param::kDy, 0.0), Get(f, param::kDz, 0.0)},
         AxisDirection(GetInt(f, param::kAxis, static_cast<int>(StandardAxis::Z)))});
}

inline const FeatureNode* FindActive(const std::string& id, const FeatureContext& context, FeatureType type) {
    for (const auto& earlier : context.earlierFeatures) {
        if (earlier.id == id && earlier.type == type && IsActive(earlier)) {
            return &earlier;
        }
    }
    return nullptr;
}
inline const FeatureNode* FindReference(
    const FeatureNode& f, const FeatureContext& context, FeatureType type) {
    return FindActive(f.referenceFeatureId, context, type);
}

inline std::string SketchMissing(const std::string& id) {
    return id.empty() ? "Select a sketch first" : "Sketch not found: '" + id + "'";
}
inline Vec3 InSpace(const Plane3& plane, const kernel::Vec2& p) {
    return plane.origin + plane.xDir * p.u + Cross(plane.normal, plane.xDir) * p.v;
}

} // namespace spark3d::document::support
