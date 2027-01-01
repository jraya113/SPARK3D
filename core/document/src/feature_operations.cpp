#include "feature_operations.hpp"

#include "face_edit_operations.hpp"
#include "feature_evaluators.hpp"
#include "frame_features.hpp"
#include "generated_features.hpp"
#include "joint_origin.hpp"
#include "lightweight_features.hpp"
#include "mesh_operations.hpp"
#include "mold_features.hpp"
#include "molded_features.hpp"
#include "part_commands.hpp"
#include "plastic_features.hpp"
#include "print_features.hpp"
#include "rocket_features.hpp"
#include "route_features.hpp"
#include "sheet_metal_features.hpp"
#include "space_sketch_features.hpp"
#include "surface_operations.hpp"
#include "weld_features.hpp"

#include "spark3d/document/component.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/kernel/sketch_profile.hpp"
#include "spark3d/kernel/surface_features.hpp"

#include <cmath>
#include <numbers>
#include <string>
#include <utility>

namespace spark3d::document {

using namespace evaluate;

namespace {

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
    const auto found = base == &f ? WorkPlaneOf(f, context) : EarlierPlane(*base, context);
    if (!found) {
        return Fail(found.error);
    }
    FeatureOutcome outcome;
    Plane3 plane = SketchPlane(found.value);
    if (const double u = Get(f, param::kPlaceU, 0.0), v = Get(f, param::kPlaceV, 0.0),
        turn = Get(f, param::kPlaceDeg, 0.0) * std::numbers::pi / 180.0;
        u != 0.0 || v != 0.0 || turn != 0.0) {
        const Vec3 x = plane.xDir;
        const Vec3 y = Cross(plane.normal, x);
        plane.origin = plane.origin + x * u + y * v;
        plane.xDir = x * std::cos(turn) + y * std::sin(turn);
    }
    outcome.plane = plane;
    return Outcome::Success(std::move(outcome));
}

Outcome WorkFeature(const kernel::Result<Plane3>& place) {
    if (!place) {
        return Fail(place.error);
    }
    FeatureOutcome outcome;
    outcome.plane = place.value;
    return Outcome::Success(std::move(outcome));
}

Outcome PlaceForJoints(const FeatureNode& f, const FeatureContext& context) {
    const auto body = context.findBody(f.targetBodyId);
    if (!body.shape) {
        return Fail("Body not found: '" + f.targetBodyId + "'");
    }
    const auto frame = FrameOf(f, [&](const std::string& id) { return FindItem(body, id); });
    if (!frame) {
        return Fail(frame.error);
    }
    FeatureOutcome out;
    out.plane = frame.value;
    return Outcome::Success(std::move(out));
}

} // namespace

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
        return reference ? EarlierAxis(*reference, context)
                         : Out::Failure("Work axis not found: '" + f.referenceFeatureId + "'");
    }
    return Out::Success({{}, AxisDirection(GetInt(f, param::kAxis, static_cast<int>(StandardAxis::Z)))});
}

kernel::Result<Plane3> ToolPlane(const FeatureNode& f, const FeatureContext& context, StandardPlane fallback) {
    using Out = kernel::Result<Plane3>;
    if (!f.toolFaceId.empty()) {
        const auto target = FindTargetFace(context, f.toolBodyId, f.toolFaceId, true);
        return target.face ? Out::Success(PlaneOfFace(target.face->info)) : Out::Failure(target.error);
    }
    if (!f.referenceFeatureId.empty()) {
        const auto* reference = FindReference(f, context, FeatureType::WorkPlane);
        return reference ? EarlierPlane(*reference, context)
                         : Out::Failure("Work plane not found: '" + f.referenceFeatureId + "'");
    }
    return Out::Success(OriginPlane(GetInt(f, param::kPlane, static_cast<int>(fallback))));
}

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

Plane3 PlaneOfFace(const kernel::FaceInfo& face) {
    const Vec3 normal = UnitOr(face.normal, {0, 0, 1});
    return {face.centroid, normal, AnyPerpendicular(normal)};
}

Plane3 PlacePlaneOf(const kernel::FaceInfo& face, bool fromArea) {
    Plane3 plane = PlaneOfFace(face);
    if (!fromArea) {
        plane.origin = face.center;
    }
    return plane;
}

Plane3 SketchPlane(const Plane3& plane) {
    Plane3 out = plane;
    out.origin = plane.normal * Dot(plane.origin, plane.normal);
    const Vec3 up = std::abs(plane.normal.z) < 0.999 ? Vec3{0, 0, 1} : Vec3{0, 1, 0};
    out.xDir = UnitOr(Cross(up, plane.normal), plane.xDir);
    return out;
}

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
    case FeatureType::WorkPoint: return WorkFeature(WorkPointOf(f, context));
    case FeatureType::Fastener: return Fastener(f, context);
    case FeatureType::Mate:
    case FeatureType::Joint: return Constrain(f, context);
    case FeatureType::SheetMetalFace:
    case FeatureType::SheetMetalFlange:
    case FeatureType::SheetMetalHem:
    case FeatureType::SheetMetalContour:
    case FeatureType::SheetMetalFold:
    case FeatureType::SheetMetalRip:
    case FeatureType::SheetMetalCorner:
    case FeatureType::SheetMetalConvert:
    case FeatureType::SheetMetalUnfold:
    case FeatureType::SheetMetalRefold:
    case FeatureType::SheetMetalPunch:
    case FeatureType::SheetMetalRoll:
    case FeatureType::SheetMetalJoin:
    case FeatureType::SheetMetalCut:
    case FeatureType::SheetMetalSide:
    case FeatureType::SheetMetalMark:
    case FeatureType::SheetMetalLoft: return EvaluateSheetMetal(f, context);
    case FeatureType::BoundaryPatch: return Patch(f, context);
    case FeatureType::LoftSurface: return LoftSurface(f);
    case FeatureType::ExtendSurface: return Extend(f, context);
    case FeatureType::StitchSurfaces: return Stitch(f, context);
    case FeatureType::TrimSurface:
    case FeatureType::ThickenFace:
    case FeatureType::OffsetSurface:
    case FeatureType::RuledSurface:
    case FeatureType::ExtendEdges:
    case FeatureType::BlendSurface:
    case FeatureType::MatchSurface:
    case FeatureType::HealSurfaces:
    case FeatureType::ControlPoints:
    case FeatureType::Untrim:
    case FeatureType::FittedSurface:
    case FeatureType::ScanSolid:
    case FeatureType::FreeSurface:
    case FeatureType::Unstitch:
    case FeatureType::ReverseNormal:
    case FeatureType::ReplaceFace: return EvaluateSurface(f, context);
    case FeatureType::MeshEdit: return ChangeMesh(f, context);
    case FeatureType::Lattice:
    case FeatureType::FacePattern:
    case FeatureType::ConnectFaces: return EvaluateLightweight(f, context);
    case FeatureType::ImportedBody: return Imported(f);
    case FeatureType::Sketch:
        if (const auto source = IsDerived(f) ? FindSource(f, &ComponentPart::sketches, "sketch") : kernel::Result<const ComponentPart::Sketch*>::Success({}); !source) {
            return Fail(source.error);
        }
        return PlaceSketch(f, context);
    case FeatureType::ExtrudeSketch: return ExtrudeSketch(f, context);
    case FeatureType::RevolveSketch: return TurnSketch(f, context);
    case FeatureType::CutParts: return CutParts(f, context);
    case FeatureType::SweepSketch: return SweepSketch(f, context);
    case FeatureType::LoftSketch: return LoftSketch(f, context);
    case FeatureType::RibSketch: return RibSketch(f, context);
    case FeatureType::CombineBodies: return CombineBodies(f, context);
    case FeatureType::SplitBody: return SplitBody(f, context);
    case FeatureType::SplitFace: return SplitFace(f, context);
    case FeatureType::AlignBody: return AlignBody(f, context);
    case FeatureType::Boss:
    case FeatureType::SnapFit:
    case FeatureType::Lip:
    case FeatureType::Rest: return EvaluatePlastic(f, context);
    case FeatureType::MoldedPart:
    case FeatureType::MoldedElement: return EvaluateMolded(f, context);
    case FeatureType::Teardrop:
    case FeatureType::Knurl:
    case FeatureType::Lightening:
    case FeatureType::BoltPocket:
    case FeatureType::TwistLock:
    case FeatureType::EdgeJoint:
    case FeatureType::BodyJoint:
    case FeatureType::PrintHinge:
    case FeatureType::SplitForBed:
    case FeatureType::FitCoupon: return EvaluatePrint(f, context);
    case FeatureType::Slot:
    case FeatureType::Grill:
    case FeatureType::RuleFillet:
    case FeatureType::Sculpt:
    case FeatureType::CopyObject:
    case FeatureType::BendPart:
    case FeatureType::Unwrap:
    case FeatureType::Mark:
    case FeatureType::Finish:
    case FeatureType::GlueJoint: return EvaluatePartCommand(f, context);
    case FeatureType::Weld: return EvaluateWeld(f, context);
    case FeatureType::Track: return EvaluateTrack(f, context);
    case FeatureType::CompositeLayup: return EvaluateLayup(f, context);
    case FeatureType::Decal: return EvaluatePartCommand(f, context);
    case FeatureType::EditFaces: return EvaluateFaceEdit(f, context);
    case FeatureType::Sketch3D: return EvaluateSpaceSketch(f, context);
    case FeatureType::MoveBody: return MoveWholeBody(f, context);
    case FeatureType::ScaleBody: return ScaleBody(f, context);
    case FeatureType::PatternSketch: return PatternSketch(f, context);
    case FeatureType::PatternPath: return PatternPath(f, context);
    case FeatureType::PatternFollow: return PatternFollow(f, context);
    case FeatureType::Coil: return TurnSketch(f, context);
    case FeatureType::Emboss: return Emboss(f, context);
    case FeatureType::Component: return Place(f, context);
    case FeatureType::Derive: return Derive(f);
    case FeatureType::DerivedParameters: return CheckDerivedParameters(f);
    case FeatureType::JointOrigin: return PlaceForJoints(f, context);
    case FeatureType::Freeform: return MakeForm(f);
    case FeatureType::GearPair:
    case FeatureType::BeltDrive:
    case FeatureType::Cam:
    case FeatureType::SplineCut:
    case FeatureType::ORing:
    case FeatureType::Shaft:
    case FeatureType::Spring:
    case FeatureType::Bearing:
    case FeatureType::BoltedJoint: return EvaluateGenerated(f, context);
    case FeatureType::Frame:
    case FeatureType::TrimMember:
    case FeatureType::EndCap:
    case FeatureType::Gusset: return EvaluateFrame(f, context);
    case FeatureType::Pipe:
    case FeatureType::Harness: return EvaluateRoute(f, context);
    case FeatureType::MoldSplit:
    case FeatureType::MoldCooling:
    case FeatureType::EjectorPins:
    case FeatureType::MoldBase: return EvaluateMold(f, context);
    case FeatureType::RocketNose:
    case FeatureType::RocketTube:
    case FeatureType::RocketTransition:
    case FeatureType::RocketFins:
    case FeatureType::RocketMotorMount:
    case FeatureType::RocketLug:
    case FeatureType::RocketLoad: return EvaluateRocketPart(f, context);
    default: return Fail("Not a shape operation");
    }
}

} // namespace spark3d::document
