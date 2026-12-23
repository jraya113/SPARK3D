#include "space_sketch_features.hpp"

#include "feature_support.hpp"
#include "spark3d/document/space_sketch.hpp"
#include "spark3d/kernel/bridge_curve.hpp"
#include "spark3d/kernel/solid_features.hpp"
#include "spark3d/kernel/space_curves.hpp"
#include "spark3d/kernel/surface_features.hpp"
#include "surface_operations.hpp"

#include <array>

namespace spark3d::document {

using namespace support;

namespace {

Outcome Curves(const kernel::Result<Shape>& curves) {
    if (!curves) {
        return Fail(curves.error);
    }
    FeatureOutcome out;
    out.curves = curves.value;
    return Outcome::Success(std::move(out));
}

/// Takes the points along that lie on edges, and everything that depends on them.
kernel::Result<bool> FollowEdges(SpaceSketch& sketch, const FeatureContext& context) {
    using Out = kernel::Result<bool>;
    bool moved = false;
    for (auto& point : sketch.points) {
        if (!point.anchor) {
            continue;
        }
        const BodyView body = context.findBody(point.anchor->bodyId);
        if (!body.shape || !body.edges) {
            return Out::Failure("A point of the 3D sketch lies on a body that is gone");
        }
        const auto edge = std::find_if(body.edges->begin(), body.edges->end(),
                                       [&](const EdgeRef& e) { return e.id == point.anchor->edgeId; });
        if (edge == body.edges->end()) {
            return Out::Failure("A point of the 3D sketch lies on an edge that is gone");
        }
        const auto at = kernel::PointOnEdge(*body.shape, edge->currentIndex, point.anchor->at);
        if (!at) {
            return Out::Failure(at.error);
        }
        if (Length(at.value - point.at) > 1.0e-9) {
            point.at = at.value;
            moved = true;
        }
    }
    if (moved && !sketch.constraints.empty()) {
        const std::string error =
            context.solveSpace ? context.solveSpace(sketch) : "This build cannot change the dimensions of a sketch";
        if (!error.empty()) {
            return Out::Failure("The constraints of the 3D sketch do not fit the edges any more: " + error);
        }
    }
    return Out::Success(moved);
}

Outcome Drawn(const FeatureNode& f, const FeatureContext& context) {
    if (!f.space || f.space->curves.empty()) {
        return Fail("Draw a line first");
    }
    if (auto damage = CheckSpaceSketch(*f.space); !damage.empty()) {
        return Fail(std::move(damage));
    }
    SpaceSketch sketch = *f.space;
    const auto moved = FollowEdges(sketch, context);
    if (!moved) {
        return Fail(moved.error);
    }
    const bool onlyHelpers = std::all_of(sketch.curves.begin(), sketch.curves.end(), [](const auto& c) { return c.construction; });
    auto out = onlyHelpers ? Outcome::Success({}) : Curves(CurvesOf(sketch));
    if (out && moved.value) {
        out.value.space = std::make_shared<const SpaceSketch>(std::move(sketch));
    }
    return out;
}

Outcome Helix(const FeatureNode& f, const FeatureContext& context) {
    const auto axis = TurnAxis(f, context);
    if (!axis) {
        return Fail(axis.error);
    }
    kernel::HelixSpec helix;
    helix.axis = axis.value;
    const Vec3 along = UnitOr(helix.axis.direction, {0, 0, 1});
    helix.axis.origin = helix.axis.origin + along * Get(f, param::kOffset, 0.0);
    helix.axis.direction = along * (GetInt(f, param::kFlipped, 0) != 0 ? -1.0 : 1.0);
    helix.pitch = Get(f, param::kPitch, 5.0);
    helix.turns = Get(f, param::kTurns, 5.0);
    const double height = Get(f, param::kHeight, 25.0);
    switch (static_cast<HelixBy>(GetInt(f, param::kHelixBy, 0))) {
    case HelixBy::PitchAndTurns: break;
    case HelixBy::PitchAndHeight:
        if (helix.pitch <= 0.0) {
            return Fail("The pitch must be larger than zero");
        }
        helix.turns = height / helix.pitch;
        break;
    case HelixBy::TurnsAndHeight:
        if (helix.turns <= 0.0) {
            return Fail("A helix needs more than zero turns");
        }
        helix.pitch = height / helix.turns;
        break;
    default: return Fail("Unknown kind of helix");
    }
    helix.taperDegrees = Get(f, param::kTaperDeg, 0.0);
    helix.leftHanded = GetInt(f, param::kLeftHanded, 0) != 0;
    return Curves(kernel::MakeHelixCurve(helix, Get(f, param::kRadius, 10.0), Get(f, param::kAngleDeg, 0.0)));
}

/// The faces of a body with these IDs, or without any, all of them.
kernel::Result<std::vector<int>> FaceNumbers(const BodyView& body, const std::vector<std::string>& ids) {
    using Out = kernel::Result<std::vector<int>>;
    std::vector<int> faces;
    if (!body.faces) {
        return Out::Failure("Select a body first");
    }
    for (const auto& face : *body.faces) {
        if (ids.empty() || std::find(ids.begin(), ids.end(), face.id) != ids.end()) {
            faces.push_back(face.currentIndex);
        }
    }
    return !ids.empty() && faces.size() != ids.size() ? Out::Failure("A selected face is gone. Select the faces again")
                                                      : Out::Success(std::move(faces));
}

kernel::Result<Shape> FacesOf(const FeatureContext& context, const std::string& bodyId, const std::vector<std::string>& ids) {
    const BodyView body = context.findBody(bodyId);
    if (!body.shape) {
        return kernel::Result<Shape>::Failure(BodyMissing(bodyId));
    }
    const auto faces = FaceNumbers(body, ids);
    return faces ? kernel::FacesOf(*body.shape, faces.value) : kernel::Result<Shape>::Failure(faces.error);
}

Outcome Projected(const FeatureNode& f, const FeatureContext& context) {
    const std::string source = f.referenceFeatureIds.empty() ? std::string() : f.referenceFeatureIds.front();
    const auto* sketch = FindLines(source, context);
    if (!sketch) {
        return Fail(SketchMissing(source));
    }
    const auto lines = LinesAsShape(*sketch);
    if (!lines) {
        return Fail(lines.error);
    }
    const BodyView body = context.findBody(f.targetBodyId);
    if (!body.shape) {
        return Fail(BodyMissing(f.targetBodyId));
    }
    const auto faces = FaceNumbers(body, f.targetFaceIds);
    if (!faces) {
        return Fail(faces.error);
    }
    const int how = GetInt(f, param::kProjection, 0);
    if (how < 0 || how > static_cast<int>(kernel::CurveProjection::ClosestPoint)) {
        return Fail("Unknown kind of projection");
    }
    Vec3 direction = sketch->plane.normal;
    const bool isOwn = !f.referenceFeatureId.empty() || !f.toolFaceId.empty() || f.parameters.contains(param::kAxis);
    if (how == static_cast<int>(kernel::CurveProjection::AlongDirection) && (isOwn || sketch->type != FeatureType::Sketch)) {
        const auto axis = TurnAxis(f, context);
        if (!axis) {
            return Fail(axis.error);
        }
        direction = axis.value.direction;
    }
    return Curves(kernel::ProjectOnFaces(lines.value, *body.shape, faces.value, static_cast<kernel::CurveProjection>(how), direction));
}

/// Far enough to leave the space that both sketches take up.
double ReachOf(const Shape& a, const Shape& b) {
    std::optional<kernel::BoundingBox> all;
    for (const auto& shape : {a, b}) {
        const auto box = KernelAdapter::ComputeBoundingBox(shape);
        if (!box) {
            continue;
        }
        if (!all) {
            all = box.value;
            continue;
        }
        all->min = {std::min(all->min.x, box.value.min.x), std::min(all->min.y, box.value.min.y), std::min(all->min.z, box.value.min.z)};
        all->max = {std::max(all->max.x, box.value.max.x), std::max(all->max.y, box.value.max.y), std::max(all->max.z, box.value.max.z)};
    }
    return all ? 1.0 + 2.0 * Length(all->max - all->min) : 1000.0;
}

Outcome TwoSketches(const FeatureNode& f, const FeatureContext& context) {
    std::array<const FeatureNode*, 2> sketches{};
    std::array<Shape, 2> lines{};
    for (std::size_t i = 0; i < 2; ++i) {
        const std::string id = i < f.referenceFeatureIds.size() ? f.referenceFeatureIds[i] : std::string();
        sketches[i] = FindLines(id, context);
        if (!sketches[i]) {
            return Fail(SketchMissing(id));
        }
        if (sketches[i]->type != FeatureType::Sketch) {
            return Fail("Only flat sketches can cross");
        }
        const auto found = LinesAsShape(*sketches[i]);
        if (!found) {
            return Fail(found.error);
        }
        lines[i] = found.value;
    }
    if (Length(Cross(sketches[0]->plane.normal, sketches[1]->plane.normal)) < 1.0e-6) {
        return Fail("The sketches lie in parallel planes, so they cannot cross");
    }
    const double reach = ReachOf(lines[0], lines[1]);
    for (std::size_t i = 0; i < 2; ++i) {
        const Vec3 way = UnitOr(sketches[i]->plane.normal, {0, 0, 1}) * reach;
        const auto back = kernel::TranslateShape(lines[i], way * -1.0);
        const auto wall = back ? kernel::ExtrudeLines(back.value, way * 2.0) : back;
        if (!wall) {
            return Fail(wall.error);
        }
        lines[i] = wall.value;
    }
    return Curves(kernel::CrossingCurves(lines[0], lines[1]));
}

Outcome Crossing(const FeatureNode& f, const FeatureContext& context) {
    const auto of = static_cast<CrossingOf>(GetInt(f, param::kCrossing, 0));
    if (of == CrossingOf::TwoSketches) {
        return TwoSketches(f, context);
    }
    const auto first = FacesOf(context, f.targetBodyId, f.targetFaceIds);
    if (!first) {
        return Fail(first.error);
    }
    if (of == CrossingOf::BodyAndPlane) {
        const auto plane = ToolPlane(f, context, StandardPlane::XY);
        if (!plane) {
            return Fail(plane.error);
        }
        Plane3 moved = plane.value;
        moved.origin = moved.origin + moved.normal * Get(f, param::kOffset, 0.0);
        const auto across = kernel::PlaneAcross(moved, first.value);
        return Curves(across ? kernel::CrossingCurves(first.value, across.value) : across);
    }
    if (of != CrossingOf::TwoBodies) {
        return Fail("Unknown kind of crossing");
    }
    if (f.toolBodyId == f.targetBodyId && (f.toolFaceId.empty() || f.targetFaceIds.empty())) {
        return Fail("Select a second body");
    }
    const auto second = FacesOf(context, f.toolBodyId,
                                f.toolFaceId.empty() ? std::vector<std::string>() : std::vector{f.toolFaceId});
    return Curves(second ? kernel::CrossingCurves(first.value, second.value) : second);
}

/// One side of a bridge: an edge of a body, or the line of a sketch.
kernel::Result<Shape> BridgedLine(const FeatureContext& context, const std::string& bodyId, const std::vector<std::string>& edges,
                                  const std::string& sketchId) {
    using Out = kernel::Result<Shape>;
    if (!sketchId.empty()) {
        const auto* sketch = FindLines(sketchId, context);
        return sketch ? PathOf(*sketch) : Out::Failure(SketchMissing(sketchId));
    }
    if (edges.empty()) {
        return Out::Failure("Select an edge or a sketch for each side of the bridge");
    }
    const BodyView body = context.findBody(bodyId);
    if (!body.shape || !body.edges) {
        return Out::Failure(BodyMissing(bodyId));
    }
    const auto edge = std::find_if(body.edges->begin(), body.edges->end(), [&](const EdgeRef& e) { return e.id == edges.front(); });
    return edge == body.edges->end() ? Out::Failure("A selected edge is gone. Select the edges again")
                                     : kernel::EdgeAsLine(*body.shape, edge->currentIndex);
}

Outcome Bridge(const FeatureNode& f, const FeatureContext& context) {
    const auto sketch = [&](std::size_t i) { return i < f.referenceFeatureIds.size() ? f.referenceFeatureIds[i] : std::string(); };
    const auto smooth = [&](const char* name) {
        return static_cast<kernel::Smoothness>(std::clamp(GetInt(f, name, static_cast<int>(kernel::Smoothness::Curvature)), 0, 3));
    };
    const auto first = BridgedLine(context, f.targetBodyId, f.targetEdgeIds, sketch(0));
    const auto second = BridgedLine(context, f.toolBodyId, f.toolEdgeIds, sketch(1));
    if (!first || !second) {
        return Fail(first ? second.error : first.error);
    }
    return Curves(kernel::BridgeCurve({first.value, Get(f, param::kAtPercent, 100.0) / 100.0, GetInt(f, param::kOtherSide, 0) != 0,
                                       smooth(param::kSmoothness), Get(f, param::kTension, 1.0)},
                                      {second.value, Get(f, param::kAtPercent2, 0.0) / 100.0, GetInt(f, param::kOtherSide2, 0) != 0,
                                       smooth(param::kSmoothness2), Get(f, param::kTension2, 1.0)}));
}

} // namespace

kernel::Result<FeatureOutcome> EvaluateSpaceSketch(const FeatureNode& f, const FeatureContext& context) {
    switch (static_cast<SpaceSource>(GetInt(f, param::kKind, 0))) {
    case SpaceSource::Drawn: return Drawn(f, context);
    case SpaceSource::Helix: return Helix(f, context);
    case SpaceSource::Projected: return Projected(f, context);
    case SpaceSource::Crossing: return Crossing(f, context);
    case SpaceSource::Bridge: return Bridge(f, context);
    }
    return Fail("Unknown kind of 3D sketch");
}

const FeatureNode* FindLines(const std::string& id, const FeatureContext& context) {
    const auto* flat = FindActive(id, context, FeatureType::Sketch);
    return flat ? flat : FindActive(id, context, FeatureType::Sketch3D);
}

kernel::Result<Shape> LoftSectionOf(const FeatureNode& sketch, bool forSurface) {
    if (sketch.type == FeatureType::Sketch3D) {
        return forSurface ? PathOf(sketch) : kernel::Result<Shape>::Failure(
            "A 3D sketch can shape a loft that makes a surface. For a solid, select flat profiles");
    }
    if (!sketch.sketch) {
        return kernel::Result<Shape>::Failure("The sketch is empty");
    }
    const auto curves = ProfileOf(*sketch.sketch);
    const auto points = LoosePointsOf(*sketch.sketch);
    if (curves.empty() && points.size() == 1) {
        return kernel::MakePointSection(InSpace(sketch.plane, points.front()));
    }
    return forSurface ? kernel::MakeLines(curves, sketch.plane) : kernel::MakeProfileFaces(curves, sketch.plane);
}

kernel::Result<Shape> PathOf(const FeatureNode& sketch) {
    if (sketch.type == FeatureType::Sketch) {
        return kernel::MakePath(ProfileOf(*sketch.sketch), sketch.plane);
    }
    return sketch.curves.IsNull() ? kernel::Result<Shape>::Failure("The 3D sketch has no lines") : kernel::AsPath(sketch.curves);
}

kernel::Result<Shape> LinesAsShape(const FeatureNode& sketch) {
    if (sketch.type == FeatureType::Sketch) {
        return kernel::MakeLines(ProfileOf(*sketch.sketch), sketch.plane);
    }
    return sketch.curves.IsNull() ? kernel::Result<Shape>::Failure("The 3D sketch has no lines")
                                  : kernel::Result<Shape>::Success(sketch.curves);
}

} // namespace spark3d::document
