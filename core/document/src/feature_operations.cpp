#include "feature_operations.hpp"

#include "spark3d/assembly/assembly_engine.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/sheet_metal_body.hpp"
#include "spark3d/kernel/helical_features.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/kernel/sketch_profile.hpp"
#include "spark3d/kernel/solid_features.hpp"
#include "spark3d/sheetmetal/sheetmetal_engine.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>
#include <optional>

namespace spark3d::document {

namespace {

using kernel::Axis3;
using kernel::KernelAdapter;
using kernel::Plane3;
using kernel::Shape;
using kernel::Vec3;
using Outcome = kernel::Result<FeatureOutcome>;

constexpr double kTolerance = 1.0e-6;
constexpr double kDegrees = 180.0 / std::numbers::pi;

Vec3 operator+(const Vec3& a, const Vec3& b) {
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}
Vec3 operator-(const Vec3& a, const Vec3& b) {
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}
Vec3 operator*(const Vec3& v, double s) {
    return {v.x * s, v.y * s, v.z * s};
}
double Dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
Vec3 Cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
double Length(const Vec3& v) {
    return std::sqrt(Dot(v, v));
}
Vec3 UnitOr(const Vec3& v, const Vec3& fallback) {
    const double length = Length(v);
    return length > 1.0e-12 ? v * (1.0 / length) : fallback;
}
/// Some unit vector at a right angle to `v`.
Vec3 AnyPerpendicular(const Vec3& v) {
    return UnitOr(Cross(std::abs(v.z) < 0.9 ? Vec3{0, 0, 1} : Vec3{1, 0, 0}, v), {1, 0, 0});
}
double AngleBetweenDeg(const Vec3& a, const Vec3& b) {
    return std::atan2(Length(Cross(a, b)), Dot(a, b)) * kDegrees;
}

double Get(const FeatureNode& f, const char* name, double fallback) {
    const auto it = f.parameters.find(name);
    return it == f.parameters.end() ? fallback : it->second;
}
int GetInt(const FeatureNode& f, const char* name, int fallback) {
    return static_cast<int>(std::lround(Get(f, name, fallback)));
}

Outcome Fail(std::string message) {
    return Outcome::Failure(std::move(message));
}
Outcome Done(const kernel::Result<Shape>& shape,
             std::optional<kernel::TopologyHistory> history = std::nullopt) {
    return shape ? Outcome::Success({shape.value, {}, false, std::move(history), {}, {}, {}}) : Fail(shape.error);
}

int SolidCount(const Shape& shape) {
    return KernelAdapter::Validate(shape).solidCount;
}
double Volume(const Shape& shape) {
    const auto volume = KernelAdapter::ComputeVolume(shape);
    return volume ? volume.value : 0.0;
}
double Area(const Shape& shape) {
    const auto area = KernelAdapter::ComputeSurfaceArea(shape);
    return area ? area.value : 0.0;
}

const FaceRef* FindFace(const BodyView& body, std::string_view faceId) {
    if (!body.faces) {
        return nullptr;
    }
    const auto it = std::find_if(
        body.faces->begin(), body.faces->end(), [&](const FaceRef& f) { return f.id == faceId; });
    return it == body.faces->end() ? nullptr : &*it;
}

std::string BodyMissing(const std::string& id) {
    return id.empty() ? "Select a body first" : "Body not found: '" + id + "'";
}
std::string FaceMissing(const std::string& id) {
    return id.empty() ? "Select a face first" : "Face not found: '" + id + "'";
}

struct TargetFace {
    BodyView body;
    const FaceRef* face = nullptr;
    std::string error;
};
TargetFace FindTargetFace(const FeatureContext& context,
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

Vec3 PointOnFace(const FeatureNode& f, const Plane3& plane) {
    return plane.origin + plane.xDir * Get(f, param::kOffsetU, 0.0) +
           Cross(plane.normal, plane.xDir) * Get(f, param::kOffsetV, 0.0);
}

// --- Work features ---

Vec3 AxisDirection(int axis) {
    switch (static_cast<StandardAxis>(axis)) {
    case StandardAxis::X: return {1, 0, 0};
    case StandardAxis::Y: return {0, 1, 0};
    case StandardAxis::Z: break;
    }
    return {0, 0, 1};
}

Plane3 OriginPlane(int plane) {
    switch (static_cast<StandardPlane>(plane)) {
    case StandardPlane::YZ: return {{}, {1, 0, 0}, {0, 1, 0}};
    case StandardPlane::XZ: return {{}, {0, 1, 0}, {1, 0, 0}};
    case StandardPlane::XY:
    case StandardPlane::Free: break;
    }
    return {{}, {0, 0, 1}, {1, 0, 0}};
}

kernel::Result<Plane3> WorkPlaneOf(const FeatureNode& f, const FeatureContext& context) {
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

kernel::Result<Axis3> WorkAxisOf(const FeatureNode& f, const FeatureContext& context) {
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

const FeatureNode* FindActive(const std::string& id, const FeatureContext& context, FeatureType type) {
    for (const auto& earlier : context.earlierFeatures) {
        if (earlier.id == id && earlier.type == type && IsActive(earlier)) {
            return &earlier;
        }
    }
    return nullptr;
}
const FeatureNode* FindReference(
    const FeatureNode& f, const FeatureContext& context, FeatureType type) {
    return FindActive(f.referenceFeatureId, context, type);
}

std::string SketchMissing(const std::string& id) {
    return id.empty() ? "Select a sketch first" : "Sketch not found: '" + id + "'";
}
Vec3 InSpace(const Plane3& plane, const kernel::Vec2& p) {
    return plane.origin + plane.xDir * p.u + Cross(plane.normal, plane.xDir) * p.v;
}

// --- Part features ---

/// Clearance hole diameter for a metric screw, ISO 273 medium series.
std::optional<double> ClearanceDiameter(double screwDiameter) {
    static const std::map<int, double> kByTenths{
        {10, 1.2},  {16, 1.8},  {20, 2.4},   {25, 2.9},   {30, 3.4},   {40, 4.5},
        {50, 5.5},  {60, 6.6},  {80, 9.0},   {100, 11.0}, {120, 13.5}, {140, 15.5},
        {160, 17.5}, {180, 20.0}, {200, 22.0}, {220, 24.0}, {240, 26.0}};
    const double tenths = screwDiameter * 10.0;
    const auto it = kByTenths.find(static_cast<int>(std::lround(tenths)));
    if (it == kByTenths.end() || std::abs(tenths - it->first) > 0.01) {
        return std::nullopt;
    }
    return it->second;
}

/// Where the holes start and which way they go.
kernel::Result<std::vector<Axis3>> HoleAxes(const FeatureNode& f, const FeatureContext& context) {
    using Out = kernel::Result<std::vector<Axis3>>;
    if (f.referenceFeatureId.empty()) {
        const auto target = FindTargetFace(context, f.targetBodyId, f.targetFaceId, true);
        if (!target.face) {
            return Out::Failure(target.error);
        }
        const Plane3 plane = PlaneOfFace(target.face->info);
        return Out::Success({{PointOnFace(f, plane), plane.normal * -1.0}});
    }
    const auto* sketch = FindReference(f, context, FeatureType::Sketch);
    if (!sketch) {
        return Out::Failure(SketchMissing(f.referenceFeatureId));
    }
    std::vector<kernel::Vec2> places = LoosePointsOf(*sketch->sketch);
    if (places.empty()) {
        for (const auto& curve : ProfileOf(*sketch->sketch)) {
            if (curve.kind == kernel::SketchCurveKind::Circle) {
                places.push_back(curve.points.front());
            }
        }
    }
    if (places.empty()) {
        return Out::Failure("The sketch has no points or circles that say where the holes go");
    }
    const double turn = GetInt(f, param::kFlipped, 0) != 0 ? 1.0 : -1.0;
    std::vector<Axis3> axes;
    for (const auto& place : places) {
        axes.push_back({InSpace(sketch->plane, place), sketch->plane.normal * turn});
    }
    return Out::Success(std::move(axes));
}

Outcome Hole(const FeatureNode& f, const FeatureContext& context) {
    const BodyView body = context.findBody(f.targetBodyId);
    if (!body.shape) {
        return Fail(BodyMissing(f.targetBodyId));
    }
    const auto axes = HoleAxes(f, context);
    if (!axes) {
        return Fail(axes.error);
    }
    const int kind = GetInt(f, param::kKind, 0);
    if (kind < 0 || kind > static_cast<int>(kernel::HoleType::Clearance)) {
        return Fail("Unknown hole type");
    }
    kernel::HoleSpec spec;
    spec.type = static_cast<kernel::HoleType>(kind);
    spec.diameter = Get(f, param::kDiameter, 6.0);
    spec.depth = Get(f, param::kDepth, 12.0);
    spec.throughAll = GetInt(f, param::kThroughAll, 0) != 0;
    if (spec.type == kernel::HoleType::Clearance) {
        const auto diameter = ClearanceDiameter(spec.diameter);
        if (!diameter) {
            return Fail("There is no standard clearance hole for this screw size. Use a size from "
                        "M1 to M24, or a simple hole");
        }
        spec.diameter = *diameter;
    }
    const double headDiameter = Get(f, param::kHeadDiameter, spec.diameter * 2.0);
    if ((spec.type == kernel::HoleType::Counterbore || spec.type == kernel::HoleType::Countersink) &&
        headDiameter <= spec.diameter) {
        return Fail("The head diameter must be larger than the hole diameter");
    }
    spec.cboreDiameter = headDiameter;
    spec.cboreDepth = Get(f, param::kHeadDepth, spec.diameter);
    spec.csinkDiameter = headDiameter;
    spec.csinkAngleDeg = Get(f, param::kHeadAngleDeg, 90.0);
    spec.pointAngleDeg = Get(f, param::kPointAngleDeg, 0.0);
    std::vector<kernel::HoleSpec> specs;
    for (const auto& axis : axes.value) {
        spec.axis = axis;
        specs.push_back(spec);
    }

    kernel::TopologyHistory history;
    Shape removed;
    const auto drilled = KernelAdapter::MakeHoles(*body.shape, specs, &history, &removed);
    if (drilled && Volume(drilled.value) >= Volume(*body.shape) - kTolerance) {
        return Fail("The hole does not touch the body at this position");
    }
    auto outcome = Done(drilled, std::move(history));
    outcome.value.steps = {{kernel::BooleanOp::Cut, removed}};
    return outcome;
}

Outcome Thread(const FeatureNode& f, const FeatureContext& context) {
    const auto target = FindTargetFace(context, f.targetBodyId, f.targetFaceId, false);
    if (!target.face) {
        return Fail(target.error);
    }
    const auto cylinder = kernel::DescribeCylinderFace(*target.body.shape, target.face->currentIndex);
    if (!cylinder) {
        return Fail("Select a cylindrical face, such as a hole or a shaft, for the thread");
    }
    const double pitch = Get(f, param::kPitch, 1.0);
    const double length = Get(f, param::kLength, cylinder.value.length);
    if (pitch <= 0.0 || pitch >= cylinder.value.radius) {
        return Fail("The thread pitch does not fit the diameter of the face");
    }
    if (length <= 0.0 || length > cylinder.value.length + kTolerance) {
        return Fail("The thread is longer than the face");
    }
    if (GetInt(f, param::kModeled, 0) == 0) {
        return Outcome::Success({}); // Only a note on the face. The solid stays as it is.
    }
    kernel::ThreadCut cut;
    cut.faceIndex = target.face->currentIndex;
    cut.pitch = pitch;
    cut.length = length;
    cut.fromFarEnd = GetInt(f, param::kFlipped, 0) != 0;
    cut.leftHanded = GetInt(f, param::kLeftHanded, 0) != 0;
    kernel::TopologyHistory history;
    Shape groove;
    const auto threaded = kernel::CutThread(*target.body.shape, cut, &history, &groove);
    auto outcome = Done(threaded, std::move(history));
    outcome.value.steps = {{kernel::BooleanOp::Cut, groove}};
    return outcome;
}

Outcome Rib(const FeatureNode& f, const FeatureContext& context) {
    const auto target = FindTargetFace(context, f.targetBodyId, f.targetFaceId, true);
    if (!target.face) {
        return Fail(target.error);
    }
    const Plane3 plane = PlaneOfFace(target.face->info);
    const double angle = Get(f, param::kAngleDeg, 0.0) / kDegrees;
    const Vec3 direction =
        plane.xDir * std::cos(angle) + Cross(plane.normal, plane.xDir) * std::sin(angle);
    const double halfLength = 0.5 * Get(f, param::kLength, 30.0);
    kernel::RibSpec spec;
    spec.start = plane.origin - direction * halfLength;
    spec.end = plane.origin + direction * halfLength;
    spec.extrudeDirection = plane.normal;
    spec.thickness = Get(f, param::kThickness, 4.0);
    spec.depth = Get(f, param::kDepth, 12.0);

    kernel::TopologyHistory history;
    const auto ribbed = KernelAdapter::MakeRib(*target.body.shape, spec, &history);
    if (ribbed && (SolidCount(ribbed.value) != SolidCount(*target.body.shape) ||
                   Volume(ribbed.value) <= Volume(*target.body.shape) + kTolerance)) {
        return Fail("The rib does not touch the body at this position");
    }
    return Done(ribbed, std::move(history));
}

Outcome Draft(const FeatureNode& f, const FeatureContext& context) {
    const auto target = FindTargetFace(context, f.targetBodyId, f.targetFaceId, true);
    if (!target.face) {
        return Fail(target.error);
    }
    const Vec3 pull = AxisDirection(GetInt(f, param::kAxis, static_cast<int>(StandardAxis::Z)));
    if (std::abs(Dot(pull, target.face->info.normal)) > 0.999) {
        return Fail("The face is at a right angle to the pull direction, so it cannot be drafted. "
                    "Select a side face or another direction");
    }
    const auto bounds = KernelAdapter::ComputeBoundingBox(*target.body.shape);
    if (!bounds) {
        return Fail(bounds.error);
    }
    kernel::DraftSpec spec;
    spec.faceIndices = {target.face->currentIndex};
    spec.pullDirection = pull;
    spec.angleDegrees = Get(f, param::kAngleDeg, 3.0);
    spec.neutralPlane = {bounds.value.min, pull, AnyPerpendicular(pull)};

    kernel::TopologyHistory history;
    const auto drafted = KernelAdapter::ApplyDraft(*target.body.shape, spec, &history);
    if (drafted && std::abs(Volume(drafted.value) - Volume(*target.body.shape)) <= kTolerance) {
        return Fail("The draft does not change the body");
    }
    return Done(drafted, std::move(history));
}

Outcome Sweep(const FeatureNode& f) {
    const double length = Get(f, param::kLength, 60.0);
    const double rise = Get(f, param::kRise, 30.0);
    const std::vector<Vec3> path{
        f.origin, f.origin + Vec3{length * 0.5, 0.0, rise * 0.25}, f.origin + Vec3{length, 0.0, rise}};
    const Vec3 start = UnitOr(path[1] - path[0], {1, 0, 0});
    const auto profile = KernelAdapter::MakeCircleFace(
        Get(f, param::kRadius, 5.0), {f.origin, start, AnyPerpendicular(start)});
    return profile ? Done(KernelAdapter::SweepAlongPath3D(profile.value, path)) : Fail(profile.error);
}

// --- Repeating ---

using Motion = std::function<kernel::Result<Shape>(const Shape&)>;

constexpr int kMostCopies = 2000;

/// Adds a moved copy for each motion: of the features in f.referenceFeatureIds, or without any, of
/// the whole body.
Outcome Repeat(const FeatureNode& f, const FeatureContext& context, const std::vector<Motion>& motions) {
    const BodyView body = context.findBody(f.targetBodyId);
    if (!body.shape) {
        return Fail(BodyMissing(f.targetBodyId));
    }
    if (motions.empty()) {
        return Fail("A pattern needs at least two copies");
    }
    if (motions.size() > kMostCopies) {
        return Fail("A pattern can have at most " + std::to_string(kMostCopies) + " copies");
    }
    if (context.targetIsComponent) {
        if (!f.referenceFeatureIds.empty()) {
            return Fail("This is a placed part. Repeat the features in its own file, or the whole part here");
        }
        FeatureOutcome outcome;
        for (const auto& motion : motions) {
            const auto copy = motion(*body.shape);
            if (!copy) {
                return Fail(copy.error);
            }
            outcome.copies.push_back(copy.value);
        }
        return Outcome::Success(std::move(outcome));
    }
    const auto copiesOf = [&](const Shape& shape, std::vector<Shape> copies) {
        for (const auto& motion : motions) {
            const auto moved = motion(shape);
            if (!moved) {
                return moved;
            }
            copies.push_back(moved.value);
        }
        return kernel::UniteSolids(copies);
    };
    if (f.referenceFeatureIds.empty()) {
        return Done(copiesOf(*body.shape, {*body.shape}));
    }

    FeatureOutcome outcome;
    outcome.shape = *body.shape;
    for (const auto& id : f.referenceFeatureIds) {
        const auto steps = context.stepsOf(id);
        if (!steps) {
            return Fail(steps.error);
        }
        for (const auto& step : steps.value) {
            if (step.op == kernel::BooleanOp::Common) {
                return Fail("A feature that keeps only the common part cannot be repeated");
            }
            const auto copies = copiesOf(step.tool, {});
            if (!copies) {
                return Fail(copies.error);
            }
            kernel::TopologyHistory history;
            const auto changed = KernelAdapter::Boolean(outcome.shape, copies.value, step.op, &history);
            if (!changed) {
                return Fail(changed.error);
            }
            if (step.op == kernel::BooleanOp::Fuse &&
                SolidCount(changed.value) > SolidCount(outcome.shape)) {
                return Fail("One of the copies does not touch the body");
            }
            outcome.shape = changed.value;
            outcome.history = outcome.history ? kernel::JoinHistories(*outcome.history, history) : history;
            outcome.steps.push_back({step.op, copies.value});
        }
    }
    if (std::abs(Volume(outcome.shape) - Volume(*body.shape)) <= kTolerance) {
        return Fail("The copies do not touch the body, so nothing would change");
    }
    return Outcome::Success(std::move(outcome));
}

Motion Shift(const Vec3& by) {
    return [by](const Shape& shape) { return kernel::TranslateShape(shape, by); };
}

/// A direction of a rectangular pattern: a straight edge of the target body, or a standard axis.
kernel::Result<Vec3> PatternDirection(const FeatureNode& f, const FeatureContext& context,
                                      std::size_t which) {
    using Out = kernel::Result<Vec3>;
    if (which >= f.targetEdgeIds.size() || f.targetEdgeIds[which].empty()) {
        return Out::Success(AxisDirection(which == 0 ? GetInt(f, param::kAxis, 0) : GetInt(f, param::kAxis2, 1)));
    }
    const BodyView body = context.findBody(f.targetBodyId);
    if (!body.shape) {
        return Out::Failure(BodyMissing(f.targetBodyId));
    }
    for (const auto& edge : *body.edges) {
        if (edge.id == f.targetEdgeIds[which]) {
            return edge.info.curveType == kernel::EdgeCurveType::Line
                       ? Out::Success(UnitOr(edge.info.end - edge.info.start, {1, 0, 0}))
                       : Out::Failure("Select a straight edge for the direction");
        }
    }
    return Out::Failure("Edge not found: '" + f.targetEdgeIds[which] + "'");
}

Outcome PatternRectangular(const FeatureNode& f, const FeatureContext& context) {
    const int countX = GetInt(f, param::kCountX, 2);
    const int countY = GetInt(f, param::kCountY, 1);
    if (countX < 1 || countY < 1 || (countX < 2 && countY < 2)) {
        return Fail("A pattern needs at least two copies");
    }
    if (countX > kMostCopies || countY > kMostCopies || countX * countY > kMostCopies) {
        return Fail("A pattern can have at most " + std::to_string(kMostCopies) + " copies");
    }
    const auto first = PatternDirection(f, context, 0);
    const auto second = PatternDirection(f, context, 1);
    if (!first || !second) {
        return Fail(!first ? first.error : second.error);
    }
    if (countX > 1 && countY > 1 && Length(Cross(first.value, second.value)) < 1.0e-6) {
        return Fail("The two directions of the pattern are the same");
    }
    const Vec3 stepX = first.value * Get(f, param::kSpacingX, 50.0);
    const Vec3 stepY = second.value * Get(f, param::kSpacingY, 50.0);
    std::vector<Motion> motions;
    for (int j = 0; j < countY; ++j) {
        for (int i = 0; i < countX; ++i) {
            if (i + j > 0) {
                motions.push_back(Shift(stepX * i + stepY * j));
            }
        }
    }
    return Repeat(f, context, motions);
}

/// The axis that a feature turns around: a round face, a work axis or a standard axis.
kernel::Result<Axis3> TurnAxis(const FeatureNode& f, const FeatureContext& context) {
    using Out = kernel::Result<Axis3>;
    if (!f.toolFaceId.empty()) {
        const auto target = FindTargetFace(context, f.toolBodyId, f.toolFaceId, false);
        if (!target.face) {
            return Out::Failure(target.error);
        }
        const auto cylinder = kernel::DescribeCylinderFace(*target.body.shape, target.face->currentIndex);
        return cylinder ? Out::Success(cylinder.value.axis) : Out::Failure("Select a round face for the axis");
    }
    if (!f.referenceFeatureId.empty()) {
        const auto* reference = FindReference(f, context, FeatureType::WorkAxis);
        return reference ? WorkAxisOf(*reference, context)
                         : Out::Failure("Work axis not found: '" + f.referenceFeatureId + "'");
    }
    return Out::Success({{}, AxisDirection(GetInt(f, param::kAxis, static_cast<int>(StandardAxis::Z)))});
}

Outcome PatternCircular(const FeatureNode& f, const FeatureContext& context) {
    const int count = GetInt(f, param::kCount, 6);
    if (count < 2 || count > kMostCopies) {
        return Fail(count < 2 ? "A pattern needs at least two copies" : "This pattern has too many copies");
    }
    const auto axis = TurnAxis(f, context);
    if (!axis) {
        return Fail(axis.error);
    }
    const double total = Get(f, param::kAngleDeg, 360.0);
    // In a full circle the last copy must not land on the first.
    const double step = total / (std::abs(std::abs(total) - 360.0) < kTolerance ? count : count - 1);
    std::vector<Motion> motions;
    for (int i = 1; i < count; ++i) {
        motions.push_back([axis = axis.value, angle = step * i](const Shape& shape) {
            return kernel::RotateShape(shape, axis, angle);
        });
    }
    return Repeat(f, context, motions);
}

/// The plane that a feature uses: a flat face, a work plane or a standard plane.
kernel::Result<Plane3> ToolPlane(const FeatureNode& f, const FeatureContext& context, StandardPlane fallback) {
    using Out = kernel::Result<Plane3>;
    if (!f.toolFaceId.empty()) {
        const auto target = FindTargetFace(context, f.toolBodyId, f.toolFaceId, true);
        return target.face ? Out::Success(PlaneOfFace(target.face->info)) : Out::Failure(target.error);
    }
    if (!f.referenceFeatureId.empty()) {
        const auto* reference = FindReference(f, context, FeatureType::WorkPlane);
        return reference ? WorkPlaneOf(*reference, context)
                         : Out::Failure("Work plane not found: '" + f.referenceFeatureId + "'");
    }
    return Out::Success(OriginPlane(GetInt(f, param::kPlane, static_cast<int>(fallback))));
}

Outcome Mirror(const FeatureNode& f, const FeatureContext& context) {
    const auto plane = ToolPlane(f, context, StandardPlane::YZ);
    if (!plane) {
        return Fail(plane.error);
    }
    return Repeat(f, context, {[&](const Shape& shape) { return KernelAdapter::MirrorShape(shape, plane.value); }});
}

/// A copy at every loose point of a sketch. The first point stands for the original.
Outcome PatternSketch(const FeatureNode& f, const FeatureContext& context) {
    const auto* sketch = FindReference(f, context, FeatureType::Sketch);
    if (!sketch) {
        return Fail(SketchMissing(f.referenceFeatureId));
    }
    const auto points = LoosePointsOf(*sketch->sketch);
    if (points.size() < 2) {
        return Fail("The sketch needs a point for the original and one for each copy");
    }
    std::vector<Motion> motions;
    for (std::size_t i = 1; i < points.size(); ++i) {
        motions.push_back(Shift(InSpace(sketch->plane, points[i]) - InSpace(sketch->plane, points[0])));
    }
    return Repeat(f, context, motions);
}

/// Copies along the line of a sketch. The start of the line stands for the original.
Outcome PatternPath(const FeatureNode& f, const FeatureContext& context) {
    const auto* sketch = FindReference(f, context, FeatureType::Sketch);
    if (!sketch) {
        return Fail(SketchMissing(f.referenceFeatureId));
    }
    const int count = GetInt(f, param::kCount, 6);
    if (count > kMostCopies) {
        return Fail("This pattern has too many copies");
    }
    const auto path = kernel::MakePath(ProfileOf(*sketch->sketch), sketch->plane);
    if (!path) {
        return Fail(path.error);
    }
    const auto places = kernel::PointsAlong(path.value, count, Get(f, param::kSpacing, 0.0));
    if (!places) {
        return Fail(places.error);
    }
    const bool parallel = GetInt(f, param::kParallel, 0) != 0;
    const Vec3 normal = sketch->plane.normal;
    const auto& first = places.value.front();
    std::vector<Motion> motions;
    for (std::size_t i = 1; i < places.value.size(); ++i) {
        const auto& place = places.value[i];
        const double angle = parallel ? 0.0
                                      : std::atan2(Dot(Cross(first.direction, place.direction), normal),
                                                   Dot(first.direction, place.direction)) * kDegrees;
        motions.push_back([=](const Shape& shape) {
            const auto turned = kernel::RotateShape(shape, {first.at, normal}, angle);
            return turned ? kernel::TranslateShape(turned.value, place.at - first.at) : turned;
        });
    }
    return Repeat(f, context, motions);
}

// --- Sketches ---

Outcome PlaceSketch(const FeatureNode& f, const FeatureContext& context) {
    if (!f.sketch) {
        return Fail("The sketch is empty");
    }
    if (auto damage = CheckSketch(*f.sketch); !damage.empty()) {
        return Fail(std::move(damage));
    }
    const FeatureNode* base = &f;
    if (!f.referenceFeatureId.empty()) {
        base = FindReference(f, context, FeatureType::WorkPlane);
        if (!base) {
            return Fail("Work plane not found: '" + f.referenceFeatureId + "'");
        }
    }
    const auto found = WorkPlaneOf(*base, context);
    if (!found) {
        return Fail(found.error);
    }
    FeatureOutcome outcome;
    outcome.plane = SketchPlane(found.value);
    return Outcome::Success(std::move(outcome));
}

const FeatureNode* SketchOf(const FeatureNode& f, const FeatureContext& context) {
    return FindReference(f, context, FeatureType::Sketch);
}

/// Joins, cuts or intersects the target body with `tool`, or makes `tool` a body of its own.
Outcome Combine(const FeatureNode& f, const FeatureContext& context, const kernel::Result<Shape>& tool) {
    if (!tool || f.targetBodyId.empty()) {
        return Done(tool);
    }
    const BodyView body = context.findBody(f.targetBodyId);
    if (!body.shape) {
        return Fail(BodyMissing(f.targetBodyId));
    }
    kernel::TopologyHistory history;
    const auto combined = KernelAdapter::Boolean(*body.shape, tool.value, f.booleanOp, &history);
    if (!combined) {
        return Fail(combined.error);
    }
    const double before = Volume(*body.shape);
    const double after = Volume(combined.value);
    switch (f.booleanOp) {
    case kernel::BooleanOp::Fuse:
        if (SolidCount(combined.value) > SolidCount(*body.shape)) {
            return Fail("The new shape does not touch the body. Make it a new body instead");
        }
        if (after <= before + kTolerance) {
            return Fail("The new shape lies inside the body, so nothing would change");
        }
        break;
    case kernel::BooleanOp::Cut:
        if (after <= kTolerance) {
            return Fail("The cut would remove the whole body");
        }
        if (after >= before - kTolerance) {
            return Fail("The cut does not touch the body. Try the other direction");
        }
        break;
    case kernel::BooleanOp::Common:
        if (after <= kTolerance) {
            return Fail("The new shape and the body do not overlap");
        }
        if (after >= before - kTolerance) {
            return Fail("The body lies inside the new shape, so nothing would change");
        }
        break;
    }
    auto outcome = Done(combined, std::move(history));
    outcome.value.steps = {{f.booleanOp, tool.value}};
    return outcome;
}

/// The solid of an extrusion to one side. `direction` is a unit vector.
kernel::Result<Shape> ExtrudeOneSide(const FeatureNode& f, const FeatureContext& context,
                                     const Shape& profile, const Vec3& origin, const Vec3& direction,
                                     double distance) {
    using Out = kernel::Result<Shape>;
    const double taper = Get(f, param::kTaperDeg, 0.0);
    const auto extent = static_cast<ExtrudeExtent>(GetInt(f, param::kExtent, 0));
    if (extent == ExtrudeExtent::Distance) {
        return distance > 0.0 ? kernel::ExtrudeTapered(profile, direction * distance, taper)
                              : Out::Failure("The extrusion distance must be positive");
    }
    if (extent == ExtrudeExtent::ToFace) {
        const auto target = FindTargetFace(context, f.toolBodyId, f.toolFaceId, false);
        return target.face ? kernel::ExtrudeToFace(profile, direction, *target.body.shape,
                                                   target.face->currentIndex, taper)
                           : Out::Failure(target.error);
    }
    const BodyView body = context.findBody(f.targetBodyId);
    if (!body.shape) {
        return Out::Failure(BodyMissing(f.targetBodyId));
    }
    if (extent == ExtrudeExtent::ToNext) {
        return kernel::ExtrudeToNext(profile, direction, *body.shape, f.booleanOp != kernel::BooleanOp::Fuse,
                                     taper);
    }
    if (extent != ExtrudeExtent::ThroughAll) {
        return Out::Failure("Unknown extrusion extent");
    }
    const double reach = kernel::ReachAlong(*body.shape, origin, direction);
    if (reach <= kTolerance) {
        return Out::Failure("The body does not lie on this side of the sketch. Try the other direction");
    }
    // A cut goes past the body, so that no thin skin can be left at its end.
    const double beyond = f.booleanOp == kernel::BooleanOp::Fuse ? 0.0 : 1.0;
    return kernel::ExtrudeTapered(profile, direction * (reach + beyond), taper);
}

Outcome ExtrudeSketch(const FeatureNode& f, const FeatureContext& context) {
    const auto* sketch = SketchOf(f, context);
    if (!sketch) {
        return Fail(SketchMissing(f.referenceFeatureId));
    }
    const Plane3& plane = sketch->plane;
    const auto profile = kernel::MakeProfileFaces(ProfileOf(*sketch->sketch), plane);
    if (!profile) {
        return Fail(profile.error);
    }
    const auto oneSide = [&](double turn, double distance) {
        return ExtrudeOneSide(f, context, profile.value, plane.origin, plane.normal * turn, distance);
    };
    const double distance = Get(f, param::kDistance, 10.0);
    double first = 0.5 * distance;
    double second = first;
    switch (static_cast<ExtrudeSide>(GetInt(f, param::kSide, 0))) {
    case ExtrudeSide::AlongNormal: return Combine(f, context, oneSide(1.0, distance));
    case ExtrudeSide::AgainstNormal: return Combine(f, context, oneSide(-1.0, distance));
    case ExtrudeSide::BothSides: break;
    case ExtrudeSide::TwoDistances:
        first = distance;
        second = Get(f, param::kDistance2, 10.0);
        break;
    default: return Fail("Unknown extrusion direction");
    }
    if (GetInt(f, param::kExtent, 0) == static_cast<int>(ExtrudeExtent::ToFace)) {
        return Fail("An extrusion to a face goes to one side only");
    }
    const auto up = oneSide(1.0, first);
    const auto down = up ? oneSide(-1.0, second) : up;
    return Combine(f, context, down ? kernel::UniteSolids({up.value, down.value}) : down);
}

Outcome SweepSketch(const FeatureNode& f, const FeatureContext& context) {
    const auto* sketch = SketchOf(f, context);
    if (!sketch) {
        return Fail(SketchMissing(f.referenceFeatureId));
    }
    kernel::Result<Shape> path;
    if (!f.referenceFeatureIds.empty()) {
        const auto* line = FindActive(f.referenceFeatureIds.front(), context, FeatureType::Sketch);
        if (!line) {
            return Fail(SketchMissing(f.referenceFeatureIds.front()));
        }
        path = kernel::MakePath(ProfileOf(*line->sketch), line->plane);
    } else {
        if (f.targetEdgeIds.empty()) {
            return Fail("Select a sketch or edges for the path");
        }
        const BodyView body = context.findBody(f.toolBodyId);
        if (!body.shape || !body.edges) {
            return Fail(BodyMissing(f.toolBodyId));
        }
        std::vector<int> edges;
        for (const auto& id : f.targetEdgeIds) {
            const auto it = std::find_if(body.edges->begin(), body.edges->end(),
                                         [&](const EdgeRef& e) { return e.id == id; });
            if (it == body.edges->end()) {
                return Fail("Edge not found: '" + id + "'");
            }
            edges.push_back(it->currentIndex);
        }
        path = kernel::MakePathFromEdges(*body.shape, edges);
    }
    if (!path) {
        return Fail(path.error);
    }
    const auto profile = kernel::MakeProfileFaces(ProfileOf(*sketch->sketch), sketch->plane);
    if (!profile) {
        return Fail(profile.error);
    }
    const auto orientation = GetInt(f, param::kParallel, 0) != 0 ? kernel::SweepOrientation::Parallel
                                                                 : kernel::SweepOrientation::FollowPath;
    return Combine(f, context, kernel::SweepFaces(profile.value, path.value, orientation));
}

Outcome LoftSketch(const FeatureNode& f, const FeatureContext& context) {
    std::vector<Shape> sections;
    for (const auto& id : f.referenceFeatureIds) {
        const auto* sketch = FindActive(id, context, FeatureType::Sketch);
        if (!sketch) {
            return Fail(SketchMissing(id));
        }
        const auto curves = ProfileOf(*sketch->sketch);
        const auto points = LoosePointsOf(*sketch->sketch);
        const auto section = curves.empty() && points.size() == 1
                                 ? kernel::MakePointSection(InSpace(sketch->plane, points.front()))
                                 : kernel::MakeProfileFaces(curves, sketch->plane);
        if (!section) {
            return Fail(section.error);
        }
        sections.push_back(section.value);
    }
    Shape centerline;
    if (!f.referenceFeatureId.empty()) {
        const auto* line = SketchOf(f, context);
        if (!line) {
            return Fail(SketchMissing(f.referenceFeatureId));
        }
        const auto path = kernel::MakePath(ProfileOf(*line->sketch), line->plane);
        if (!path) {
            return Fail(path.error);
        }
        centerline = path.value;
    }
    return Combine(f, context,
                   kernel::LoftSections(sections, GetInt(f, param::kRuled, 0) != 0, centerline));
}

Outcome RibSketch(const FeatureNode& f, const FeatureContext& context) {
    const auto* sketch = SketchOf(f, context);
    if (!sketch) {
        return Fail(SketchMissing(f.referenceFeatureId));
    }
    const BodyView body = context.findBody(f.targetBodyId);
    if (!body.shape) {
        return Fail(BodyMissing(f.targetBodyId));
    }
    kernel::SketchRib rib;
    rib.curves = ProfileOf(*sketch->sketch);
    rib.plane = sketch->plane;
    rib.thickness = Get(f, param::kThickness, 3.0);
    rib.withinPlane = GetInt(f, param::kGrow, 0) == static_cast<int>(RibDirection::WithinSketch);
    rib.flipped = GetInt(f, param::kFlipped, 0) != 0;
    FeatureNode join = f;
    join.booleanOp = kernel::BooleanOp::Fuse;
    return Combine(join, context, kernel::MakeRibFromCurves(*body.shape, rib));
}

/// The axis that the "axisLine" parameter names.
kernel::Result<Axis3> SketchAxis(const FeatureNode& f, const FeatureNode& sketch) {
    using Out = kernel::Result<Axis3>;
    const Plane3& plane = sketch.plane;
    const int lineId = GetInt(f, param::kAxisLine, kSketchAxisV);
    if (lineId == kSketchAxisU) {
        return Out::Success({plane.origin, plane.xDir});
    }
    if (lineId == kSketchAxisV) {
        return Out::Success({plane.origin, Cross(plane.normal, plane.xDir)});
    }
    const auto* line = FindCurve(*sketch.sketch, lineId);
    if (!line || line->kind != kernel::SketchCurveKind::Line) {
        return Out::Failure("The sketch no longer has the line that was the axis");
    }
    const auto ends = GeometryOf(*sketch.sketch, *line).points;
    return Out::Success({InSpace(plane, ends[0]), InSpace(plane, ends[1]) - InSpace(plane, ends[0])});
}

/// Turns or winds the profile of a sketch around an axis of the same sketch.
Outcome TurnSketch(const FeatureNode& f, const FeatureContext& context) {
    const auto* sketch = SketchOf(f, context);
    if (!sketch) {
        return Fail(SketchMissing(f.referenceFeatureId));
    }
    const auto axis = SketchAxis(f, *sketch);
    if (!axis) {
        return Fail(axis.error);
    }
    const auto profile = kernel::MakeProfileFaces(ProfileOf(*sketch->sketch), sketch->plane);
    if (!profile) {
        return Fail(profile.error);
    }
    if (f.type == FeatureType::RevolveSketch) {
        return Combine(f, context,
                       kernel::RevolveFaces(profile.value, axis.value, Get(f, param::kAngleDeg, 360.0)));
    }
    kernel::HelixSpec helix;
    helix.axis = axis.value;
    helix.pitch = Get(f, param::kPitch, 5.0);
    helix.turns = Get(f, param::kTurns, 5.0);
    helix.taperDegrees = Get(f, param::kTaperDeg, 0.0);
    helix.leftHanded = GetInt(f, param::kLeftHanded, 0) != 0;
    return Combine(f, context, kernel::SweepHelix(profile.value, helix));
}

Outcome Emboss(const FeatureNode& f, const FeatureContext& context) {
    const auto* sketch = SketchOf(f, context);
    if (!sketch) {
        return Fail(SketchMissing(f.referenceFeatureId));
    }
    const auto target = FindTargetFace(context, f.targetBodyId, f.targetFaceId, false);
    if (!target.face) {
        return Fail(target.error);
    }
    const auto profile = kernel::MakeProfileFaces(ProfileOf(*sketch->sketch), sketch->plane);
    if (!profile) {
        return Fail(profile.error);
    }
    const bool engrave = GetInt(f, param::kEngrave, 0) != 0;
    FeatureNode change = f;
    change.booleanOp = engrave ? kernel::BooleanOp::Cut : kernel::BooleanOp::Fuse;
    return Combine(change, context,
                   kernel::MakeEmboss(profile.value, *target.body.shape, target.face->currentIndex,
                                      Get(f, param::kDepth, 1.0), engrave));
}

// --- Bodies ---

Outcome CombineBodies(const FeatureNode& f, const FeatureContext& context) {
    if (f.targetBodyId.empty() || f.toolBodyIds.empty()) {
        return Fail("Select a body and at least one other body to combine it with");
    }
    std::vector<Shape> tools;
    for (const auto& id : f.toolBodyIds) {
        const BodyView tool = context.findBody(id);
        if (!tool.shape) {
            return Fail(BodyMissing(id));
        }
        if (id == f.targetBodyId) {
            return Fail("A body cannot be combined with itself");
        }
        tools.push_back(*tool.shape);
    }
    auto outcome = Combine(f, context, kernel::UniteSolids(tools));
    if (outcome && GetInt(f, param::kKeepTools, 0) == 0) {
        outcome.value.removedBodyIds = f.toolBodyIds;
    }
    return outcome;
}

Outcome SplitBody(const FeatureNode& f, const FeatureContext& context) {
    const BodyView body = context.findBody(f.targetBodyId);
    if (!body.shape) {
        return Fail(BodyMissing(f.targetBodyId));
    }
    kernel::Result<Shape> front;
    if (const auto* sketch = f.toolFaceId.empty() ? SketchOf(f, context) : nullptr) {
        front = kernel::SideOfCurves(ProfileOf(*sketch->sketch), sketch->plane, *body.shape);
    } else {
        auto plane = ToolPlane(f, context, StandardPlane::XY);
        if (!plane) {
            return Fail(plane.error);
        }
        plane.value.origin = plane.value.origin + plane.value.normal * Get(f, param::kOffset, 0.0);
        front = kernel::SideOfPlane(plane.value, *body.shape);
    }
    if (!front) {
        return Fail(front.error);
    }
    const auto keep = static_cast<KeepSide>(GetInt(f, param::kKeep, 0));
    const auto kept = keep == KeepSide::Back ? kernel::BooleanOp::Cut : kernel::BooleanOp::Common;
    const auto other = keep == KeepSide::Back ? kernel::BooleanOp::Common : kernel::BooleanOp::Cut;
    kernel::TopologyHistory history;
    const auto target = KernelAdapter::Boolean(*body.shape, front.value, kept, &history);
    const auto rest = KernelAdapter::Boolean(*body.shape, front.value, other);
    if (!target || !rest || Volume(target.value) <= kTolerance || Volume(rest.value) <= kTolerance) {
        return Fail("The cut does not go through the body");
    }
    FeatureOutcome outcome;
    outcome.changedTarget = target.value;
    outcome.history = std::move(history);
    if (keep == KeepSide::Both) {
        outcome.shape = rest.value;
    } else {
        outcome.steps = {{kept, front.value}};
    }
    return Outcome::Success(std::move(outcome));
}

Outcome MoveWholeBody(const FeatureNode& f, const FeatureContext& context) {
    const BodyView body = context.findBody(f.targetBodyId);
    if (!body.shape) {
        return Fail(BodyMissing(f.targetBodyId));
    }
    auto axis = TurnAxis(f, context);
    if (!axis) {
        return Fail(axis.error);
    }
    if (f.toolFaceId.empty() && f.referenceFeatureId.empty()) {
        axis.value.origin = f.origin; // A standard axis gives the direction only.
    }
    const auto turned = kernel::RotateShape(*body.shape, axis.value, Get(f, param::kAngleDeg, 0.0));
    if (!turned) {
        return Fail(turned.error);
    }
    auto outcome = Done(kernel::TranslateShape(
        turned.value, {Get(f, param::kDx, 0.0), Get(f, param::kDy, 0.0), Get(f, param::kDz, 0.0)}));
    outcome.value.onlyMoved = true;
    return outcome;
}

Outcome ScaleBody(const FeatureNode& f, const FeatureContext& context) {
    const BodyView body = context.findBody(f.targetBodyId);
    if (!body.shape) {
        return Fail(BodyMissing(f.targetBodyId));
    }
    auto outcome = Done(kernel::ScaleShape(*body.shape, f.origin, Get(f, param::kFactor, 1.0)));
    outcome.value.onlyMoved = true;
    return outcome;
}

// --- Assembly ---

Outcome Fastener(const FeatureNode& f, const FeatureContext& context) {
    const int kind = GetInt(f, param::kKind, 0);
    if (kind < 0 || kind > static_cast<int>(assembly::FastenerType::FlatWasher)) {
        return Fail("Unknown fastener type");
    }
    assembly::FastenerSpec spec;
    spec.type = static_cast<assembly::FastenerType>(kind);
    spec.standard = GetInt(f, param::kStandard, 0) == 0 ? assembly::FastenerStandard::ISO
                                                        : assembly::FastenerStandard::ANSI;
    spec.nominalDiameterMm = Get(f, param::kDiameter, 8.0);
    spec.lengthMm = Get(f, param::kLength, 25.0);
    const auto fastener = assembly::AssemblyEngine::GenerateFastener(spec);
    if (!fastener) {
        return Fail(fastener.error);
    }
    if (f.targetFaceId.empty()) {
        return Done(kernel::TranslateShape(fastener.value, f.origin));
    }
    const auto target = FindTargetFace(context, f.targetBodyId, f.targetFaceId, true);
    if (!target.face) {
        return Fail(target.error);
    }
    Plane3 plane = PlaneOfFace(target.face->info);
    plane.origin = PointOnFace(f, plane);
    return Done(kernel::PlaceOnFrame(fastener.value, plane));
}

/// The point and direction by which a constraint holds a face.
struct Connector {
    Axis3 axis;
    bool isCylinder = false;
};
kernel::Result<Connector> ConnectorOf(const FeatureContext& context,
                                      const std::string& bodyId,
                                      const std::string& faceId) {
    using Out = kernel::Result<Connector>;
    const auto target = FindTargetFace(context, bodyId, faceId, false);
    if (!target.face) {
        return Out::Failure(target.error);
    }
    if (target.face->info.surfaceType == kernel::FaceSurfaceType::Plane) {
        const Plane3 plane = PlaneOfFace(target.face->info);
        return Out::Success({{plane.origin, plane.normal}, false});
    }
    const auto cylinder = kernel::DescribeCylinderFace(*target.body.shape, target.face->currentIndex);
    if (!cylinder) {
        return Out::Failure("Constraints need flat or cylindrical faces");
    }
    Axis3 axis = cylinder.value.axis;
    axis.origin = axis.origin + axis.direction * (0.5 * cylinder.value.length);
    return Out::Success({axis, true});
}

/// How far the constrained faces are from where the constraint wants them.
struct ConstraintError {
    double angleDeg = 0.0;
    double distance = 0.0;
    [[nodiscard]] bool IsZero() const { return angleDeg < 1.0e-3 && distance < 1.0e-3; }
};
kernel::Result<ConstraintError> MeasureConstraint(const FeatureNode& f, const FeatureContext& context) {
    using Out = kernel::Result<ConstraintError>;
    const auto fixed = ConnectorOf(context, f.toolBodyId, f.toolFaceId);
    const auto moving = ConnectorOf(context, f.targetBodyId, f.targetFaceId);
    if (!fixed || !moving) {
        return Out::Failure(!fixed ? fixed.error : moving.error);
    }
    const Axis3& a = fixed.value.axis;
    const Axis3& b = moving.value.axis;
    const double angle = AngleBetweenDeg(a.direction, b.direction);
    const Vec3 between = b.origin - a.origin;
    const double along = Dot(between, a.direction);
    ConstraintError error;

    if (f.type == FeatureType::Mate) {
        switch (static_cast<MateKind>(GetInt(f, param::kKind, 0))) {
        case MateKind::Mate:
            error = {180.0 - angle, std::abs(along - Get(f, param::kOffset, 0.0))};
            break;
        case MateKind::Flush:
            error = {angle, std::abs(along - Get(f, param::kOffset, 0.0))};
            break;
        case MateKind::Angle:
            error.angleDeg = std::abs(angle - Get(f, param::kAngleDeg, 0.0));
            break;
        }
        return Out::Success(error);
    }
    const auto kind = static_cast<JointKind>(GetInt(f, param::kKind, 0));
    error.angleDeg = fixed.value.isCylinder ? std::min(angle, 180.0 - angle) : 180.0 - angle;
    error.distance = Length(between - a.direction * along);
    const bool slides = kind == JointKind::Slider || kind == JointKind::Cylindrical;
    error.distance += std::abs(along - (slides ? Get(f, param::kOffset, 0.0) : 0.0));
    return Out::Success(error);
}

/// Turns the moving body by the smallest angle that points `from` along `to`.
kernel::Result<Shape> TurnTowards(
    const Shape& shape, const Vec3& pivot, const Vec3& from, const Vec3& to) {
    const double angle = AngleBetweenDeg(from, to);
    if (angle < 1.0e-9) {
        return kernel::Result<Shape>::Success(shape);
    }
    return kernel::RotateShape(
        shape, {pivot, UnitOr(Cross(from, to), AnyPerpendicular(from))}, angle);
}

/// Moves f.targetBodyId so that its face meets the face on f.toolBodyId, which stays in place.
Outcome Constrain(const FeatureNode& f, const FeatureContext& context) {
    if (f.targetBodyId == f.toolBodyId) {
        return Fail("Select faces on two different bodies");
    }
    const auto fixed = ConnectorOf(context, f.toolBodyId, f.toolFaceId);
    const auto moving = ConnectorOf(context, f.targetBodyId, f.targetFaceId);
    if (!fixed || !moving) {
        return Fail(!fixed ? fixed.error : moving.error);
    }
    const Shape& start = *context.findBody(f.targetBodyId).shape;
    const Axis3& a = fixed.value.axis;
    const Axis3& b = moving.value.axis;
    const double offset = Get(f, param::kOffset, 0.0);
    const int kind = GetInt(f, param::kKind, 0);
    kernel::Result<Shape> moved;

    if (f.type == FeatureType::Mate) {
        if (fixed.value.isCylinder || moving.value.isCylinder) {
            return Fail("This constraint needs two flat faces. Use a joint for cylindrical faces");
        }
        const double along = Dot(b.origin - a.origin, a.direction);
        const Vec3 slide = a.direction * (offset - along);
        switch (static_cast<MateKind>(kind)) {
        case MateKind::Mate:
        case MateKind::Flush: {
            const bool flush = static_cast<MateKind>(kind) == MateKind::Flush;
            moved = TurnTowards(start, b.origin, b.direction, a.direction * (flush ? 1.0 : -1.0));
            if (moved) {
                moved = kernel::TranslateShape(moved.value, slide);
            }
            break;
        }
        case MateKind::Angle: {
            const double wanted = Get(f, param::kAngleDeg, 0.0);
            if (wanted < 0.0 || wanted > 180.0) {
                return Fail("The angle must be between 0 and 180 degrees");
            }
            const Vec3 hinge =
                UnitOr(Cross(a.direction, b.direction), AnyPerpendicular(a.direction));
            moved = kernel::RotateShape(
                start, {b.origin, hinge}, wanted - AngleBetweenDeg(a.direction, b.direction));
            break;
        }
        default:
            return Fail("Unknown constraint type");
        }
    } else {
        if (kind < 0 || kind > static_cast<int>(JointKind::Cylindrical)) {
            return Fail("Unknown joint type");
        }
        if (fixed.value.isCylinder != moving.value.isCylinder) {
            return Fail("A joint needs two flat faces or two cylindrical faces");
        }
        const bool sameWay = fixed.value.isCylinder && Dot(a.direction, b.direction) >= 0.0;
        moved = TurnTowards(start, b.origin, b.direction, a.direction * (sameWay ? 1.0 : -1.0));
        const auto joint = static_cast<JointKind>(kind);
        const bool slides = joint == JointKind::Slider || joint == JointKind::Cylindrical;
        const bool turns = joint == JointKind::Rotational || joint == JointKind::Cylindrical;
        if (moved) {
            moved = kernel::TranslateShape(
                moved.value, a.origin - b.origin + a.direction * (slides ? offset : 0.0));
        }
        if (moved && turns) {
            moved = kernel::RotateShape(moved.value, a, Get(f, param::kAngleDeg, 0.0));
        }
    }
    if (!moved) {
        return Fail(moved.error);
    }

    // The faces of a moved body keep their order, so measure earlier constraints by index.
    std::vector<FaceRef> movedFaces = *context.findBody(f.targetBodyId).faces;
    const auto infos = KernelAdapter::EnumerateFaces(moved.value);
    for (auto& face : movedFaces) {
        if (face.currentIndex >= 0 && face.currentIndex < static_cast<int>(infos.size())) {
            face.info = infos[static_cast<std::size_t>(face.currentIndex)];
        }
    }
    FeatureContext after = context;
    after.findBody = [&](std::string_view id) {
        BodyView view = context.findBody(id);
        if (id == f.targetBodyId) {
            view.shape = &moved.value;
            view.faces = &movedFaces;
        }
        return view;
    };
    for (const auto& earlier : context.earlierFeatures) {
        const bool isConstraint =
            earlier.type == FeatureType::Mate || earlier.type == FeatureType::Joint;
        if (!isConstraint || !IsActive(earlier) ||
            (earlier.targetBodyId != f.targetBodyId && earlier.toolBodyId != f.targetBodyId)) {
            continue;
        }
        const auto before = MeasureConstraint(earlier, context);
        const auto now = MeasureConstraint(earlier, after);
        if (before && before.value.IsZero() && (!now || !now.value.IsZero())) {
            return Fail("This would break the earlier constraint '" +
                        (earlier.name.empty() ? earlier.id : earlier.name) + "'");
        }
    }
    return Outcome::Success({moved.value, {}, true, {}, {}, {}, {}});
}

// --- Sheet metal ---

Outcome SheetMetalFace(const FeatureNode& f) {
    const auto body = DescribeSheetMetalBody({f}, f.outputBodyId);
    if (!body) {
        return Fail(body.error);
    }
    const auto face = sheetmetal::SheetMetalEngine::MakeBaseFace(
        body.value.widthMm, body.value.lengthMm, body.value.rule);
    return face ? Done(kernel::TranslateShape(face.value, f.origin)) : Fail(face.error);
}

Outcome SheetMetalBend(const FeatureNode& f, const FeatureContext& context) {
    const BodyView view = context.findBody(f.targetBodyId);
    if (!view.shape) {
        return Fail(BodyMissing(f.targetBodyId));
    }
    std::vector<FeatureNode> history = context.earlierFeatures;
    history.push_back(f);
    const auto described = DescribeSheetMetalBody(history, f.targetBodyId);
    if (!described) {
        return Fail(described.error);
    }
    const SheetMetalBody& body = described.value;
    if (body.flanges.size() > 1) {
        return Fail("This part already has a flange or hem. Only one is supported so far");
    }
    if (!body.otherFeature.empty()) {
        return Fail("Add the flange or hem before '" + body.otherFeature +
                    "'. The bend rebuilds the sheet, so that feature would be lost");
    }
    if (body.wasMoved) {
        return Fail("Add the flange or hem before constraining the part in the assembly");
    }
    const auto& bend = body.flanges.front();
    if (bend.flangeLengthMm <= 0.0) {
        return Fail("The length must be positive");
    }
    const auto bent =
        bend.isHem ? sheetmetal::SheetMetalEngine::AddHem(body.widthMm, body.lengthMm,
                                                          bend.flangeLengthMm, bend.hemGapMm, body.rule)
                   : sheetmetal::SheetMetalEngine::AddEdgeFlange(body.widthMm, body.lengthMm, bend,
                                                                 body.rule);
    if (!bent) {
        return Fail(bent.error);
    }
    if (SolidCount(bent.value) != 1 || Volume(bent.value) <= Volume(*view.shape) + kTolerance) {
        return Fail("The bend could not be added to the sheet");
    }
    return Done(kernel::TranslateShape(bent.value, body.origin));
}

// --- Surfaces ---

Outcome Patch(const FeatureNode& f, const FeatureContext& context) {
    const BodyView body = context.findBody(f.targetBodyId);
    if (!body.shape) {
        return Fail(BodyMissing(f.targetBodyId));
    }
    std::vector<Shape> boundary;
    if (!f.targetFaceId.empty()) {
        const auto* face = FindFace(body, f.targetFaceId);
        if (!face) {
            return Fail(FaceMissing(f.targetFaceId));
        }
        const auto shape = KernelAdapter::GetFaceSubShape(*body.shape, face->currentIndex);
        const auto loop = shape ? kernel::OuterBoundary(shape.value) : shape;
        if (!loop) {
            return Fail(loop.error);
        }
        boundary.push_back(loop.value);
    }
    for (const auto& id : f.targetEdgeIds) {
        const auto it = std::find_if(body.edges->begin(), body.edges->end(),
                                     [&](const EdgeRef& e) { return e.id == id; });
        if (it == body.edges->end()) {
            return Fail("Edge not found: '" + id + "'");
        }
        const auto edge = KernelAdapter::GetEdgeSubShape(*body.shape, it->currentIndex);
        if (!edge) {
            return Fail(edge.error);
        }
        if (f.targetEdgeIds.size() == 1 && !kernel::IsClosedEdge(edge.value)) {
            return Fail("The edge is not a closed loop. Select a round edge or a face");
        }
        boundary.push_back(edge.value);
    }
    if (boundary.empty()) {
        return Fail("Select a face or a closed edge for the patch");
    }
    const auto patch = KernelAdapter::BoundaryPatch(boundary);
    if (patch && Area(patch.value) <= kTolerance) {
        return Fail("The patch is empty");
    }
    return Done(patch);
}

Outcome LoftSurface(const FeatureNode& f) {
    const double height = Get(f, param::kHeight, 30.0);
    if (height <= 0.0) {
        return Fail("The height must be positive");
    }
    Plane3 bottom;
    bottom.origin = f.origin;
    Plane3 top = bottom;
    top.origin.z += height;
    const auto first = KernelAdapter::MakeCircleFace(Get(f, param::kRadiusBottom, 20.0), bottom);
    const auto second = KernelAdapter::MakeCircleFace(Get(f, param::kRadiusTop, 12.0), top);
    if (!first || !second) {
        return Fail(!first ? first.error : second.error);
    }
    return Done(KernelAdapter::LoftedSurface({first.value, second.value}));
}

Outcome Extend(const FeatureNode& f, const FeatureContext& context) {
    const auto target = FindTargetFace(context, f.targetBodyId, f.targetFaceId, true);
    if (!target.face) {
        return Fail(target.error);
    }
    const auto face = KernelAdapter::GetFaceSubShape(*target.body.shape, target.face->currentIndex);
    if (!face) {
        return Fail(face.error);
    }
    return Done(KernelAdapter::ExtendSurface(face.value, Get(f, param::kDistance, 5.0)));
}

Outcome Trim(const FeatureNode& f, const FeatureContext& context) {
    const BodyView surface = context.findBody(f.targetBodyId);
    const BodyView tool = context.findBody(f.toolBodyId);
    if (!surface.shape || !tool.shape) {
        return Fail(BodyMissing(!surface.shape ? f.targetBodyId : f.toolBodyId));
    }
    if (SolidCount(*surface.shape) > 0) {
        return Fail("Trim works on surfaces. Select a surface body");
    }
    if (SolidCount(*tool.shape) == 0) {
        return Fail("Trim needs a solid body as the cutting tool");
    }
    const auto trimmed = KernelAdapter::TrimSurface(*surface.shape, *tool.shape);
    if (trimmed) {
        const double area = Area(trimmed.value);
        if (area <= kTolerance) {
            return Fail("The cutting tool covers the whole surface, so nothing would be left");
        }
        if (area >= Area(*surface.shape) - kTolerance) {
            return Fail("The cutting tool does not touch the surface");
        }
    }
    return Done(trimmed);
}

Outcome Stitch(const FeatureNode& f, const FeatureContext& context) {
    if (f.toolBodyIds.size() < 2) {
        return Fail("Stitch needs at least two surface bodies");
    }
    std::vector<Shape> faces;
    for (const auto& id : f.toolBodyIds) {
        const BodyView body = context.findBody(id);
        if (!body.shape) {
            return Fail(BodyMissing(id));
        }
        if (SolidCount(*body.shape) > 0) {
            return Fail("Stitch works on surfaces, and '" + id + "' is a solid");
        }
        for (const auto& face : *body.faces) {
            const auto shape = KernelAdapter::GetFaceSubShape(*body.shape, face.currentIndex);
            if (!shape) {
                return Fail(shape.error);
            }
            faces.push_back(shape.value);
        }
    }
    const auto stitched = KernelAdapter::StitchSurfaces(faces, 1.0e-3, true);
    if (!stitched) {
        return Fail(stitched.error);
    }
    if (kernel::CountConnectedParts(stitched.value) != 1) {
        return Fail("The surfaces do not meet along shared edges, so they cannot be stitched");
    }
    return Outcome::Success({stitched.value, f.toolBodyIds, false, {}, {}, {}, {}});
}

Outcome Thicken(const FeatureNode& f, const FeatureContext& context) {
    const auto target = FindTargetFace(context, f.targetBodyId, f.targetFaceId, false);
    if (!target.face) {
        return Fail(target.error);
    }
    const auto face = KernelAdapter::GetFaceSubShape(*target.body.shape, target.face->currentIndex);
    if (!face) {
        return Fail(face.error);
    }
    const auto solid = KernelAdapter::ThickenSurface(face.value, Get(f, param::kThickness, 2.5));
    if (solid && SolidCount(solid.value) != 1) {
        return Fail("This face could not be thickened into a solid");
    }
    return Done(solid);
}

Outcome Imported(const FeatureNode& f) {
    if (!f.importedBrep) {
        return Fail("The imported body has no geometry");
    }
    return Done(KernelAdapter::DeserializeBrep(*f.importedBrep));
}

Outcome MakeForm(const FeatureNode& f) {
    if (!f.cage) {
        return Fail("The form has no points");
    }
    auto form = freeform::ShapeOf(*f.cage);
    if (!form) {
        return Fail(form.error);
    }
    return Done(kernel::Result<kernel::Shape>::Success(std::move(form.value.shape)));
}

Outcome Place(const FeatureNode& f) {
    if (!f.component) {
        return Fail("The component has no part file");
    }
    if (f.component->shape.IsNull()) {
        return Fail(f.component->error);
    }
    auto placed = Done(kernel::PlaceOnFrame(f.component->shape, f.plane));
    if (placed) {
        placed.value.faceIds = &f.component->faceIds;
        placed.value.edgeIds = &f.component->edgeIds;
    }
    return placed;
}

template <typename T>
Outcome WorkFeature(const kernel::Result<T>& resolved) {
    return resolved ? Outcome::Success({}) : Fail(resolved.error);
}

} // namespace

Plane3 PlaneOfFace(const kernel::FaceInfo& face) {
    const Vec3 normal = UnitOr(face.normal, {0, 0, 1});
    return {face.centroid, normal, AnyPerpendicular(normal)};
}

Plane3 SketchPlane(const Plane3& plane) {
    Plane3 out = plane;
    out.origin = plane.normal * Dot(plane.origin, plane.normal);
    const Vec3 up = std::abs(plane.normal.z) < 0.999 ? Vec3{0, 0, 1} : Vec3{0, 1, 0};
    out.xDir = UnitOr(Cross(up, plane.normal), plane.xDir);
    return out;
}

bool IsShapeOperation(FeatureType type) {
    return type >= FeatureType::Hole && type != FeatureType::Constraint;
}

Outcome EvaluateShapeOperation(const FeatureNode& f, const FeatureContext& context) {
    switch (f.type) {
    case FeatureType::Hole: return Hole(f, context);
    case FeatureType::Thread: return Thread(f, context);
    case FeatureType::Rib: return Rib(f, context);
    case FeatureType::Draft: return Draft(f, context);
    case FeatureType::Sweep: return Sweep(f);
    case FeatureType::PatternRectangular: return PatternRectangular(f, context);
    case FeatureType::PatternCircular: return PatternCircular(f, context);
    case FeatureType::Mirror: return Mirror(f, context);
    case FeatureType::WorkPlane: return WorkFeature(WorkPlaneOf(f, context));
    case FeatureType::WorkAxis: return WorkFeature(WorkAxisOf(f, context));
    case FeatureType::WorkPoint: return Outcome::Success({});
    case FeatureType::Fastener: return Fastener(f, context);
    case FeatureType::Mate:
    case FeatureType::Joint: return Constrain(f, context);
    case FeatureType::SheetMetalFace: return SheetMetalFace(f);
    case FeatureType::SheetMetalFlange:
    case FeatureType::SheetMetalHem: return SheetMetalBend(f, context);
    case FeatureType::BoundaryPatch: return Patch(f, context);
    case FeatureType::LoftSurface: return LoftSurface(f);
    case FeatureType::ExtendSurface: return Extend(f, context);
    case FeatureType::TrimSurface: return Trim(f, context);
    case FeatureType::StitchSurfaces: return Stitch(f, context);
    case FeatureType::ThickenFace: return Thicken(f, context);
    case FeatureType::ImportedBody: return Imported(f);
    case FeatureType::Sketch: return PlaceSketch(f, context);
    case FeatureType::ExtrudeSketch: return ExtrudeSketch(f, context);
    case FeatureType::RevolveSketch: return TurnSketch(f, context);
    case FeatureType::SweepSketch: return SweepSketch(f, context);
    case FeatureType::LoftSketch: return LoftSketch(f, context);
    case FeatureType::RibSketch: return RibSketch(f, context);
    case FeatureType::CombineBodies: return CombineBodies(f, context);
    case FeatureType::SplitBody: return SplitBody(f, context);
    case FeatureType::MoveBody: return MoveWholeBody(f, context);
    case FeatureType::ScaleBody: return ScaleBody(f, context);
    case FeatureType::PatternSketch: return PatternSketch(f, context);
    case FeatureType::PatternPath: return PatternPath(f, context);
    case FeatureType::Coil: return TurnSketch(f, context);
    case FeatureType::Emboss: return Emboss(f, context);
    case FeatureType::Component: return Place(f);
    case FeatureType::Freeform: return MakeForm(f);
    default: return Fail("Not a shape operation");
    }
}

} // namespace spark3d::document
