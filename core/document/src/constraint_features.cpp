#include "feature_evaluators.hpp"

#include "spark3d/assembly/assembly_engine.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::document::evaluate {

namespace {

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
        return Out::Failure("Select flat or round faces");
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

} // namespace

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
    Plane3 plane = PlacePlaneOf(target.face->info, f.placedFromArea);
    plane.origin = PointOnFace(f, plane);
    return Done(kernel::PlaceOnFrame(fastener.value, plane));
}

/// Moves the target body once, so that the centers of two faces meet.
Outcome AlignBody(const FeatureNode& f, const FeatureContext& context) {
    if (f.targetBodyId == f.toolBodyId) {
        return Fail("Select faces on two different bodies");
    }
    const auto moving = ConnectorOf(context, f.targetBodyId, f.targetFaceId);
    const auto fixed = moving ? ConnectorOf(context, f.toolBodyId, f.toolFaceId) : moving;
    if (!fixed) {
        return Fail(fixed.error);
    }
    const Axis3& a = fixed.value.axis;
    const Axis3& b = moving.value.axis;
    // Two flat faces look at each other. An axis turns the shorter way.
    const bool areFlat = !fixed.value.isCylinder && !moving.value.isCylinder;
    double sense = areFlat || Dot(a.direction, b.direction) < 0.0 ? -1.0 : 1.0;
    if (GetInt(f, param::kFlipped, 0) != 0) {
        sense = -sense;
    }
    auto moved = TurnTowards(*context.findBody(f.targetBodyId).shape, b.origin, b.direction, a.direction * sense);
    if (moved) {
        moved = kernel::TranslateShape(moved.value, a.origin - b.origin + a.direction * Get(f, param::kOffset, 0.0));
    }
    if (moved) {
        moved = kernel::RotateShape(moved.value, a, Get(f, param::kAngleDeg, 0.0));
    }
    if (!moved) {
        return Fail(moved.error);
    }
    auto outcome = Done(moved);
    outcome.value.onlyMoved = true;
    return outcome;
}

namespace {

std::optional<Outcome> PlaceMate(const kernel::Result<Connector>& fixed, const kernel::Result<Connector>& moving, const Axis3& b,
                                 const Axis3& a, double offset, int kind, kernel::Result<Shape>& moved, const Shape& start,
                                 const FeatureNode& f) {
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
    return std::nullopt;
}

std::optional<Outcome> PlaceJoint(int kind, const kernel::Result<Connector>& fixed, const kernel::Result<Connector>& moving,
                                  const Axis3& a, const Axis3& b, kernel::Result<Shape>& moved, const Shape& start, double offset,
                                  const FeatureNode& f) {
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
    return std::nullopt;
}

} // namespace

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
        if (auto early = PlaceMate(fixed, moving, b, a, offset, kind, moved, start, f)) {
            return std::move(*early);
        }
    } else {
        if (auto early = PlaceJoint(kind, fixed, moving, a, b, moved, start, offset, f)) {
            return std::move(*early);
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

} // namespace spark3d::document::evaluate
