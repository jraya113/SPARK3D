#include "basic_features.hpp"

#include "edge_rounds.hpp"
#include "face_origins.hpp"
#include "feature_operations.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "target_bodies.hpp"
#include "topology_ids.hpp"
#include "wall_names.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <vector>

namespace spark3d::document {

namespace {

constexpr double kPi = 3.14159265358979323846;

double ParamOr(const FeatureNode& f, const char* key, double fallback) {
    const auto it = f.parameters.find(key);
    return it == f.parameters.end() ? fallback : it->second;
}

CommandResult EvaluateBox(const FeatureNode& f, TargetBodies& targets) {
    const std::string outId = OutputOf(f);
    const double dx = ParamOr(f, "dx", 10.0);
    const double dy = ParamOr(f, "dy", 10.0);
    const double dz = ParamOr(f, "dz", 10.0);
    auto res = kernel::KernelAdapter::MakeBox(dx, dy, dz, f.origin);
    if (!res) {
        return CommandResult::Failure("Box", res.error);
    }
    targets.Put(outId, f.name, res.value);
    return CommandResult::Success("Box", {outId}, {f.id});
}

CommandResult EvaluateCylinder(const FeatureNode& f, TargetBodies& targets) {
    const std::string outId = OutputOf(f);
    const double r = ParamOr(f, "radius", 5.0);
    const double h = ParamOr(f, "height", 10.0);
    auto res = kernel::KernelAdapter::MakeCylinder(r, h, {f.origin, f.direction});
    if (!res) {
        return CommandResult::Failure("Cylinder", res.error);
    }
    targets.Put(outId, f.name, res.value);
    return CommandResult::Success("Cylinder", {outId}, {f.id});
}

CommandResult EvaluateSphere(const FeatureNode& f, TargetBodies& targets) {
    const std::string outId = OutputOf(f);
    const double r = ParamOr(f, "radius", 5.0);
    auto res = kernel::KernelAdapter::MakeSphere(r, f.origin);
    if (!res) {
        return CommandResult::Failure("Sphere", res.error);
    }
    targets.Put(outId, f.name, res.value);
    return CommandResult::Success("Sphere", {outId}, {f.id});
}

CommandResult EvaluateCone(const FeatureNode& f, TargetBodies& targets) {
    const std::string outId = OutputOf(f);
    const double r1 = ParamOr(f, "radiusBottom", 5.0);
    const double r2 = ParamOr(f, "radiusTop", 2.0);
    const double h = ParamOr(f, "height", 10.0);
    auto res = kernel::KernelAdapter::MakeCone(r1, r2, h, {f.origin, f.direction});
    if (!res) {
        return CommandResult::Failure("Cone", res.error);
    }
    targets.Put(outId, f.name, res.value);
    return CommandResult::Success("Cone", {outId}, {f.id});
}

CommandResult EvaluateTorus(const FeatureNode& f, TargetBodies& targets) {
    const std::string outId = OutputOf(f);
    const double major = ParamOr(f, "majorRadius", 10.0);
    const double minor = ParamOr(f, "minorRadius", 2.0);
    auto res = kernel::KernelAdapter::MakeTorus(major, minor, {f.origin, f.direction});
    if (!res) {
        return CommandResult::Failure("Torus", res.error);
    }
    targets.Put(outId, f.name, res.value);
    return CommandResult::Success("Torus", {outId}, {f.id});
}

CommandResult EvaluateExtrudeRect(const FeatureNode& f, TargetBodies& targets) {
    const std::string outId = OutputOf(f);
    const double w = ParamOr(f, "width", 10.0);
    const double h = ParamOr(f, "height", 10.0);
    const double d = ParamOr(f, "distance", 10.0);
    auto face = kernel::KernelAdapter::MakeRectangleFace(w, h, f.plane);
    if (!face) {
        return CommandResult::Failure("ExtrudeRect", face.error);
    }
    auto solid = kernel::KernelAdapter::Extrude(face.value, f.direction, d);
    if (!solid) {
        return CommandResult::Failure("ExtrudeRect", solid.error);
    }
    targets.Put(outId, f.name, solid.value);
    return CommandResult::Success("ExtrudeRect", {outId}, {f.id});
}

CommandResult EvaluateExtrudeCircle(const FeatureNode& f, TargetBodies& targets) {
    const std::string outId = OutputOf(f);
    const double r = ParamOr(f, "radius", 5.0);
    const double d = ParamOr(f, "distance", 10.0);
    auto face = kernel::KernelAdapter::MakeCircleFace(r, f.plane);
    if (!face) {
        return CommandResult::Failure("ExtrudeCircle", face.error);
    }
    auto solid = kernel::KernelAdapter::Extrude(face.value, f.direction, d);
    if (!solid) {
        return CommandResult::Failure("ExtrudeCircle", solid.error);
    }
    targets.Put(outId, f.name, solid.value);
    return CommandResult::Success("ExtrudeCircle", {outId}, {f.id});
}

CommandResult EvaluateExtrudePolygon(const FeatureNode& f, TargetBodies& targets) {
    const std::string outId = OutputOf(f);
    const double d = ParamOr(f, "distance", 10.0);
    auto face = kernel::KernelAdapter::MakePolygonFace(f.polygon, f.plane);
    if (!face) {
        return CommandResult::Failure("ExtrudePolygon", face.error);
    }
    auto solid = kernel::KernelAdapter::Extrude(face.value, f.direction, d);
    if (!solid) {
        return CommandResult::Failure("ExtrudePolygon", solid.error);
    }
    targets.Put(outId, f.name, solid.value);
    return CommandResult::Success("ExtrudePolygon", {outId}, {f.id});
}

CommandResult EvaluateRevolveRect(const FeatureNode& f, TargetBodies& targets) {
    const std::string outId = OutputOf(f);
    const double w = ParamOr(f, "width", 5.0);
    const double h = ParamOr(f, "height", 10.0);
    const double angle = ParamOr(f, "angleRadians", 2.0 * kPi);
    auto face = kernel::KernelAdapter::MakeRectangleFace(w, h, f.plane);
    if (!face) {
        return CommandResult::Failure("RevolveRect", face.error);
    }
    auto solid = kernel::KernelAdapter::Revolve(face.value, {f.origin, f.direction}, angle);
    if (!solid) {
        return CommandResult::Failure("RevolveRect", solid.error);
    }
    targets.Put(outId, f.name, solid.value);
    return CommandResult::Success("RevolveRect", {outId}, {f.id});
}

CommandResult EvaluateLoftCircles(const FeatureNode& f, TargetBodies& targets) {
    const std::string outId = OutputOf(f);
    const double r0 = ParamOr(f, "radiusBottom", 5.0);
    const double r1 = ParamOr(f, "radiusTop", 2.5);
    const double h = ParamOr(f, "height", 10.0);
    kernel::Plane3 p0 = f.plane;
    kernel::Plane3 p1 = f.plane;
    p1.origin.x += f.plane.normal.x * h;
    p1.origin.y += f.plane.normal.y * h;
    p1.origin.z += f.plane.normal.z * h;
    auto f0 = kernel::KernelAdapter::MakeCircleFace(r0, p0);
    auto f1 = kernel::KernelAdapter::MakeCircleFace(r1, p1);
    if (!f0 || !f1) {
        return CommandResult::Failure("LoftCircles", !f0 ? f0.error : f1.error);
    }
    auto solid = kernel::KernelAdapter::Loft({f0.value, f1.value}, true, false);
    if (!solid) {
        return CommandResult::Failure("LoftCircles", solid.error);
    }
    targets.Put(outId, f.name, solid.value);
    return CommandResult::Success("LoftCircles", {outId}, {f.id});
}

CommandResult EvaluateBoolean(FeatureNode& f, TargetBodies& targets) {
    const std::string outId = OutputOf(f);
    kernel::TopologyHistory shapeHistory;
    BodyRecord* lhs = targets.Find(f.targetBodyId);
    BodyRecord* rhs = targets.Find(f.toolBodyId);
    if (!lhs || !rhs) {
        return CommandResult::Failure(
            "Boolean",
            "Target or tool body not found ('" + f.targetBodyId + "', '" +
                f.toolBodyId + "')");
    }
    auto res = kernel::KernelAdapter::Boolean(lhs->shape, rhs->shape, f.booleanOp, &shapeHistory);
    if (!res) {
        return CommandResult::Failure("Boolean", res.error);
    }
    const BodyRecord tool = *rhs; // A new body moves the others in memory.
    BodyRecord& body = targets.Put(outId, f.name, res.value, outId == lhs->id ? &shapeHistory : nullptr);
    if (outId == f.targetBodyId) {
        KeepToolNames(f, tool, body);
    }
    return CommandResult::Success("Boolean", {outId}, {f.id});
}

CommandResult EvaluateFillet(const FeatureNode& f, TargetBodies& targets) {
    kernel::TopologyHistory shapeHistory;
    BodyRecord* target = targets.Find(f.targetBodyId);
    if (!target) {
        return CommandResult::Failure(
            "Fillet", "Target body not found: '" + f.targetBodyId + "'");
    }
    kernel::Result<kernel::Shape> res;
    if (IsFullRound(f)) {
        std::vector<int> faces;
        for (const auto& id : f.targetFaceIds) {
            const auto index = ResolveFace(*target, id);
            if (!index) {
                return CommandResult::Failure("Fillet", "Face ID not found: '" + id + "'");
            }
            faces.push_back(*index);
        }
        res = RoundFully(f, target->shape, faces, shapeHistory);
    } else {
        const auto edges = EdgesToChange(f, *target);
        if (!edges) {
            return CommandResult::Failure("Fillet", edges.error);
        }
        res = RoundEdges(f, target->shape, edges.value, shapeHistory);
    }
    if (!res) {
        return CommandResult::Failure("Fillet", res.error);
    }
    UpdateTopologyIds(*target, res.value, f.id, &shapeHistory);
    return CommandResult::Success("Fillet", {target->id}, {f.id});
}

CommandResult EvaluateChamfer(const FeatureNode& f, TargetBodies& targets) {
    kernel::TopologyHistory shapeHistory;
    BodyRecord* target = targets.Find(f.targetBodyId);
    if (!target) {
        return CommandResult::Failure(
            "Chamfer", "Target body not found: '" + f.targetBodyId + "'");
    }
    const auto edges = EdgesToChange(f, *target);
    if (!edges) {
        return CommandResult::Failure("Chamfer", edges.error);
    }
    const kernel::ChamferSpec spec{edges.value,
                                   ParamOr(f, param::kDistance, 1.0),
                                   ParamOr(f, param::kDistance2, 0.0),
                                   ParamOr(f, param::kAngleDeg, 0.0),
                                   ParamOr(f, param::kFlipped, 0.0) != 0.0,
                                   ParamOr(f, param::kPartLength, 0.0),
                                   ParamOr(f, param::kPartStart, 0.0),
                                   ParamOr(f, param::kPartFromEnd, 0.0) != 0.0};
    auto res = kernel::KernelAdapter::ChamferEdges(target->shape, spec, &shapeHistory);
    if (!res) {
        return CommandResult::Failure("Chamfer", res.error);
    }
    UpdateTopologyIds(*target, res.value, f.id, &shapeHistory);
    return CommandResult::Success("Chamfer", {target->id}, {f.id});
}

CommandResult EvaluatePushPullFace(const FeatureNode& f, TargetBodies& targets) {
    kernel::TopologyHistory shapeHistory;
    BodyRecord* target = targets.Find(f.targetBodyId);
    if (!target) {
        return CommandResult::Failure(
            "PushPullFace", "Target body not found: '" + f.targetBodyId + "'");
    }
    const auto faceIdx = ResolveFace(*target, f.targetFaceId);
    if (!faceIdx) {
        return CommandResult::Failure(
            "PushPullFace", "Face ID not found: '" + f.targetFaceId + "'");
    }
    const double offset = ParamOr(f, "offset", 0.0);
    auto res = kernel::KernelAdapter::PushPullFace(target->shape, *faceIdx, offset, &shapeHistory);
    if (!res) {
        return CommandResult::Failure("PushPullFace", res.error);
    }
    UpdateTopologyIds(*target, res.value, f.id, &shapeHistory);
    return CommandResult::Success("PushPullFace", {target->id}, {f.id});
}

CommandResult EvaluateShell(FeatureNode& f, TargetBodies& targets) {
    kernel::TopologyHistory shapeHistory;
    BodyRecord* target = targets.Find(f.targetBodyId);
    if (!target) {
        return CommandResult::Failure("Shell", "Target body not found: '" + f.targetBodyId + "'");
    }
    std::vector<int> openIndices;
    for (const auto& fid : f.targetFaceIds) {
        if (const auto idx = ResolveFace(*target, fid)) {
            openIndices.push_back(*idx);
        } else {
            return CommandResult::Failure("Shell", "Face ID not found: '" + fid + "'");
        }
    }
    const double thickness = ParamOr(f, param::kThickness, -1.0);
    kernel::HollowSpec walls;
    (thickness < 0.0 ? walls.inside : walls.outside) = std::abs(thickness);
    if (const double other = ParamOr(f, param::kThickness2, 0.0); other > 0.0) {
        walls.outside = other;
    }
    const auto others = std::min(openIndices.size(), static_cast<std::size_t>(std::max(0.0, ParamOr(f, param::kOtherWalls, 0.0))));
    walls.otherFaces.assign(openIndices.end() - static_cast<std::ptrdiff_t>(others), openIndices.end());
    openIndices.resize(openIndices.size() - others);
    walls.openFaces = openIndices;
    walls.otherThickness = ParamOr(f, param::kOtherThickness, 0.0);
    auto res = kernel::KernelAdapter::HollowSolid(target->shape, walls, &shapeHistory);
    if (!res) {
        return CommandResult::Failure("Shell", res.error);
    }
    const BodyRecord before = *target;
    UpdateTopologyIds(*target, res.value, f.id, &shapeHistory);
    KeepWallNames(f, before, *target);
    return CommandResult::Success("Shell", {target->id}, {f.id});
}

CommandResult EvaluateDeleteFaces(const FeatureNode& f, TargetBodies& targets) {
    kernel::TopologyHistory shapeHistory;
    BodyRecord* target = targets.Find(f.targetBodyId);
    if (!target) {
        return CommandResult::Failure("DeleteFaces", "Target body not found: '" + f.targetBodyId + "'");
    }
    std::vector<int> faceIndices;
    for (const auto& fid : f.targetFaceIds) {
        if (const auto idx = ResolveFace(*target, fid)) {
            faceIndices.push_back(*idx);
        } else {
            return CommandResult::Failure("DeleteFaces", "Face ID not found: '" + fid + "'");
        }
    }
    auto res = kernel::KernelAdapter::DeleteFaceAndHeal(target->shape, faceIndices, &shapeHistory);
    if (!res) {
        return CommandResult::Failure("DeleteFaces", res.error);
    }
    UpdateTopologyIds(*target, res.value, f.id, &shapeHistory);
    return CommandResult::Success("DeleteFaces", {target->id}, {f.id});
}

CommandResult EvaluateOffsetFace(const FeatureNode& f, TargetBodies& targets) {
    kernel::TopologyHistory shapeHistory;
    BodyRecord* target = targets.Find(f.targetBodyId);
    if (!target) {
        return CommandResult::Failure("OffsetFace", "Target body not found: '" + f.targetBodyId + "'");
    }
    const auto faceIdx = ResolveFace(*target, f.targetFaceId);
    if (!faceIdx) {
        return CommandResult::Failure("OffsetFace", "Face ID not found: '" + f.targetFaceId + "'");
    }
    auto res = kernel::KernelAdapter::OffsetFace(target->shape, *faceIdx, ParamOr(f, "offset", 0.0), &shapeHistory);
    if (!res) {
        return CommandResult::Failure("OffsetFace", res.error);
    }
    UpdateTopologyIds(*target, res.value, f.id, &shapeHistory);
    return CommandResult::Success("OffsetFace", {target->id}, {f.id});
}

CommandResult EvaluateMoveFace(const FeatureNode& f, TargetBodies& targets) {
    kernel::TopologyHistory shapeHistory;
    BodyRecord* target = targets.Find(f.targetBodyId);
    if (!target) {
        return CommandResult::Failure("MoveFace", "Target body not found: '" + f.targetBodyId + "'");
    }
    const auto faceIdx = ResolveFace(*target, f.targetFaceId);
    if (!faceIdx) {
        return CommandResult::Failure("MoveFace", "Face ID not found: '" + f.targetFaceId + "'");
    }
    const kernel::Vec3 tr{ParamOr(f, "dx", 0.0), ParamOr(f, "dy", 0.0), ParamOr(f, "dz", 0.0)};
    auto res = kernel::KernelAdapter::MoveFace(target->shape, *faceIdx, tr, &shapeHistory);
    if (!res) {
        return CommandResult::Failure("MoveFace", res.error);
    }
    UpdateTopologyIds(*target, res.value, f.id, &shapeHistory);
    return CommandResult::Success("MoveFace", {target->id}, {f.id});
}

CommandResult EvaluateRotateFace(const FeatureNode& f, TargetBodies& targets) {
    kernel::TopologyHistory shapeHistory;
    BodyRecord* target = targets.Find(f.targetBodyId);
    if (!target) {
        return CommandResult::Failure("RotateFace", "Target body not found: '" + f.targetBodyId + "'");
    }
    const auto faceIdx = ResolveFace(*target, f.targetFaceId);
    if (!faceIdx) {
        return CommandResult::Failure("RotateFace", "Face ID not found: '" + f.targetFaceId + "'");
    }
    auto res = kernel::KernelAdapter::RotateFace(
        target->shape, *faceIdx, {f.origin, f.direction}, ParamOr(f, "angleDeg", 0.0), &shapeHistory);
    if (!res) {
        return CommandResult::Failure("RotateFace", res.error);
    }
    UpdateTopologyIds(*target, res.value, f.id, &shapeHistory);
    return CommandResult::Success("RotateFace", {target->id}, {f.id});
}

} // namespace

CommandResult EvaluateBasicFeature(FeatureNode& f, TargetBodies& targets) {
    switch (f.type) {
    case FeatureType::Box:
        return EvaluateBox(f, targets);
    case FeatureType::Cylinder:
        return EvaluateCylinder(f, targets);
    case FeatureType::Sphere:
        return EvaluateSphere(f, targets);
    case FeatureType::Cone:
        return EvaluateCone(f, targets);
    case FeatureType::Torus:
        return EvaluateTorus(f, targets);
    case FeatureType::ExtrudeRect:
        return EvaluateExtrudeRect(f, targets);
    case FeatureType::ExtrudeCircle:
        return EvaluateExtrudeCircle(f, targets);
    case FeatureType::ExtrudePolygon:
        return EvaluateExtrudePolygon(f, targets);
    case FeatureType::RevolveRect:
        return EvaluateRevolveRect(f, targets);
    case FeatureType::LoftCircles:
        return EvaluateLoftCircles(f, targets);
    case FeatureType::Boolean:
        return EvaluateBoolean(f, targets);
    case FeatureType::Fillet:
        return EvaluateFillet(f, targets);
    case FeatureType::Chamfer:
        return EvaluateChamfer(f, targets);
    case FeatureType::PushPullFace:
        return EvaluatePushPullFace(f, targets);
    case FeatureType::Shell:
        return EvaluateShell(f, targets);
    case FeatureType::DeleteFaces:
        return EvaluateDeleteFaces(f, targets);
    case FeatureType::OffsetFace:
        return EvaluateOffsetFace(f, targets);
    case FeatureType::MoveFace:
        return EvaluateMoveFace(f, targets);
    case FeatureType::RotateFace:
        return EvaluateRotateFace(f, targets);
    default:
        break; // Shape operations are evaluated by EvaluateShapeOperation.
    }
    return CommandResult::Failure("EvaluateFeature", "Unknown feature type");
}

} // namespace spark3d::document
