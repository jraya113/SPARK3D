#include "surface_operations.hpp"

#include "feature_support.hpp"
#include "space_sketch_features.hpp"
#include "spark3d/document/free_surfaces.hpp"
#include "spark3d/document/scan_cover.hpp"
#include "spark3d/document/scan_solid.hpp"
#include "spark3d/document/sketch_data.hpp"
#include "spark3d/kernel/fitted_surface.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/kernel/space_curves.hpp"
#include "spark3d/kernel/surface_blend.hpp"
#include "spark3d/kernel/surface_features.hpp"
#include "spark3d/kernel/surface_heal.hpp"
#include "spark3d/kernel/surface_points.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <utility>

namespace spark3d::document {

namespace {

using namespace support;

bool IsOn(const FeatureNode& f, const char* name) {
    return Get(f, name, 0.0) != 0.0;
}
bool IsSurface(const Shape& shape) {
    return SolidCount(shape) == 0;
}

/// The current indices of faces or edges. `missing` says that one of them is gone.
template <typename Ref>
kernel::Result<std::vector<int>> IndicesOf(const std::vector<Ref>& refs, const std::vector<std::string>& ids, std::string (*missing)(const std::string&)) {
    using Out = kernel::Result<std::vector<int>>;
    std::vector<int> indices;
    for (const auto& id : ids) {
        const auto it = std::find_if(refs.begin(), refs.end(), [&](const Ref& ref) { return ref.id == id; });
        if (it == refs.end()) {
            return Out::Failure(missing(id));
        }
        indices.push_back(it->currentIndex);
    }
    return Out::Success(std::move(indices));
}

/// Runs `action(shape, indices)` for the edges that the feature names.
template <typename Action>
Outcome OnEdges(const FeatureNode& f, const FeatureContext& context, const Action& action) {
    const BodyView body = context.findBody(f.targetBodyId);
    if (!body.shape || !body.edges) {
        return Fail(BodyMissing(f.targetBodyId));
    }
    if (f.targetEdgeIds.empty()) {
        return Fail("Select at least one edge");
    }
    const auto edges = IndicesOf(*body.edges, f.targetEdgeIds, EdgeMissing);
    return edges ? Done(action(*body.shape, edges.value)) : Fail(edges.error);
}

/// Runs `action(shape, indices)` for the faces that the feature names.
template <typename Action>
Outcome OnFaces(const FeatureNode& f, const FeatureContext& context, const Action& action) {
    const BodyView body = context.findBody(f.targetBodyId);
    if (!body.shape || !body.faces) {
        return Fail(BodyMissing(f.targetBodyId));
    }
    auto ids = f.targetFaceIds;
    if (!f.targetFaceId.empty()) {
        ids.push_back(f.targetFaceId);
    }
    if (ids.empty()) {
        return Fail("Select a face first");
    }
    const auto faces = IndicesOf(*body.faces, ids, FaceMissing);
    return faces ? Done(action(*body.shape, faces.value)) : Fail(faces.error);
}

Outcome Ruled(const FeatureNode& f, const FeatureContext& context) {
    kernel::RuledSpec spec;
    spec.length = Get(f, param::kLength, 10.0);
    spec.otherFace = IsOn(f, param::kOtherSide);
    const bool flipped = IsOn(f, param::kFlipped);
    const auto kind = static_cast<RuledKind>(std::lround(Get(f, param::kKind, 0.0)));
    if (kind == RuledKind::AlongAxis) {
        const double sense = flipped ? -1.0 : 1.0;
        const auto axis = static_cast<StandardAxis>(std::lround(Get(f, param::kAxis, 2.0)));
        spec.alongDirection = true;
        spec.direction = {axis == StandardAxis::X ? sense : 0.0, axis == StandardAxis::Y ? sense : 0.0,
                          axis == StandardAxis::Z ? sense : 0.0};
    } else {
        spec.angleDegrees = Get(f, param::kAngleDeg, 0.0) + (kind == RuledKind::Tangent ? 90.0 : 0.0);
        if (flipped) {
            spec.angleDegrees = 180.0 - spec.angleDegrees;
        }
    }
    return OnEdges(f, context, [&](const Shape& body, const std::vector<int>& edges) {
        return kernel::RuledFromEdges(body, edges, spec);
    });
}

Outcome Trim(const FeatureNode& f, const FeatureContext& context) {
    const BodyView surface = context.findBody(f.targetBodyId);
    if (!surface.shape) {
        return Fail(BodyMissing(f.targetBodyId));
    }
    if (!IsSurface(*surface.shape)) {
        return Fail("Trim works on surfaces. Select a surface body");
    }
    const auto sketch = std::find_if(context.earlierFeatures.begin(), context.earlierFeatures.end(), [&](const auto& e) {
        return IsActive(e) && e.id == f.referenceFeatureId && e.type == FeatureType::Sketch && e.sketch;
    });
    kernel::Result<Shape> tool;
    if (f.toolFaceId.empty() && !f.toolBodyId.empty()) {
        const BodyView body = context.findBody(f.toolBodyId);
        if (!body.shape) {
            return Fail(BodyMissing(f.toolBodyId));
        }
        tool = kernel::Result<Shape>::Success(*body.shape);
    } else if (sketch != context.earlierFeatures.end() && f.toolFaceId.empty()) {
        const auto curves = ProfileOf(*sketch->sketch);
        if (!IsClosedProfile(*sketch->sketch)) {
            tool = kernel::SideOfCurves(curves, sketch->plane, *surface.shape);
        } else {
            tool = ThroughOutline(*sketch, *surface.shape);
        }
    } else {
        const auto plane = ToolPlane(f, context, StandardPlane::XY);
        if (!plane) {
            return Fail(plane.error);
        }
        tool = kernel::SideOfPlane(plane.value, *surface.shape);
    }
    return tool ? Done(kernel::TrimWith(*surface.shape, tool.value, IsOn(f, param::kFlipped))) : Fail(tool.error);
}

Outcome Replace(const FeatureNode& f, const FeatureContext& context) {
    const BodyView surface = context.findBody(f.toolBodyId);
    if (!surface.shape) {
        return Fail(f.toolBodyId.empty() ? "Select the surface that shapes the new face" : BodyMissing(f.toolBodyId));
    }
    return OnFaces(f, context, [&](const Shape& body, const std::vector<int>& faces) {
        return kernel::ReplaceFaceWith(body, faces.front(), *surface.shape);
    });
}

kernel::Smoothness SmoothnessOf(const FeatureNode& f, const char* name) {
    return static_cast<kernel::Smoothness>(std::clamp(GetInt(f, name, static_cast<int>(kernel::Smoothness::Curvature)), 0, 3));
}

/// Runs `action(shape, indices)` for the edges on the second body.
template <typename Action>
Outcome WithToolEdges(const FeatureNode& f, const FeatureContext& context, const char* missing, const Action& action) {
    const BodyView body = context.findBody(f.toolBodyId);
    if (f.toolEdgeIds.empty() || f.toolBodyId.empty()) {
        return Fail(missing);
    }
    if (!body.shape || !body.edges) {
        return Fail(BodyMissing(f.toolBodyId));
    }
    const auto edges = IndicesOf(*body.edges, f.toolEdgeIds, EdgeMissing);
    return edges ? action(*body.shape, edges.value) : Fail(edges.error);
}

Outcome Blend(const FeatureNode& f, const FeatureContext& context) {
    return WithToolEdges(f, context, "Select the edges on the other side", [&](const Shape& other, const std::vector<int>& others) {
        return OnEdges(f, context, [&](const Shape& body, const std::vector<int>& edges) {
            return kernel::BlendEdges(
                {body, edges, SmoothnessOf(f, param::kSmoothness), Get(f, param::kTension, 1.0), IsOn(f, param::kOtherSide)},
                {other, others, SmoothnessOf(f, param::kSmoothness2), Get(f, param::kTension2, 1.0), IsOn(f, param::kOtherSide2)});
        });
    });
}

Outcome Match(const FeatureNode& f, const FeatureContext& context) {
    return WithToolEdges(f, context, "Select the edge to match", [&](const Shape& other, const std::vector<int>& others) {
        return OnEdges(f, context, [&](const Shape& body, const std::vector<int>& edges) {
            return kernel::MatchEdge(body, edges.front(), other, others.front(),
                                     {SmoothnessOf(f, param::kSmoothness), Get(f, param::kReachPercent, 100.0) / 100.0,
                                      IsOn(f, param::kNearest), IsOn(f, param::kOtherSide)});
        });
    });
}

Outcome Heal(const FeatureNode& f, const FeatureContext& context) {
    if (f.toolBodyIds.empty()) {
        return Fail("Select at least one body");
    }
    std::vector<Shape> bodies;
    for (const auto& id : f.toolBodyIds) {
        const BodyView body = context.findBody(id);
        if (!body.shape) {
            return Fail(BodyMissing(id));
        }
        bodies.push_back(*body.shape);
    }
    const auto healed = kernel::HealSurfaces(
        bodies, {Get(f, param::kGap, 0.1), Get(f, param::kSmallest, 0.01), Get(f, param::kHoleSize, 0.0), IsOn(f, param::kMergeFaces)});
    return healed ? Outcome::Success({healed.value.shape, f.toolBodyIds, false, {}, {}, {}, {}}) : Fail(healed.error);
}

Outcome UndoTrim(const FeatureNode& f, const FeatureContext& context) {
    const BodyView body = context.findBody(f.targetBodyId);
    if (!body.shape || !body.faces || !body.edges) {
        return Fail(BodyMissing(f.targetBodyId));
    }
    const auto faces = IndicesOf(*body.faces, f.targetFaceIds, FaceMissing);
    const auto edges = IndicesOf(*body.edges, f.targetEdgeIds, EdgeMissing);
    if (!faces || !edges) {
        return Fail(faces ? edges.error : faces.error);
    }
    return Done(kernel::Untrim(*body.shape, {faces.value, edges.value, IsOn(f, param::kOutline)}));
}

Outcome TakeApart(const FeatureNode& f, const FeatureContext& context) {
    const BodyView body = context.findBody(f.targetBodyId);
    if (!body.shape || !body.faces) {
        return Fail(BodyMissing(f.targetBodyId));
    }
    const auto faces = IndicesOf(*body.faces, f.targetFaceIds, FaceMissing);
    if (!faces) {
        return Fail(faces.error);
    }
    const auto parts = kernel::Unstitch(*body.shape, faces.value, IsOn(f, param::kEach));
    if (!parts) {
        return Fail(parts.error);
    }
    FeatureOutcome outcome;
    outcome.changedTarget = parts.value.front();
    for (std::size_t i = 1; i < parts.value.size(); ++i) {
        if (i == 1) {
            outcome.shape = parts.value[i];
        } else {
            outcome.others.push_back({f.outputBodyId + ".s" + std::to_string(i), f.name, parts.value[i], std::nullopt});
        }
    }
    return Outcome::Success(std::move(outcome));
}

Outcome Reverse(const FeatureNode& f, const FeatureContext& context) {
    const BodyView body = context.findBody(f.targetBodyId);
    if (!body.shape) {
        return Fail(BodyMissing(f.targetBodyId));
    }
    auto outcome = Done(kernel::TurnOver(*body.shape));
    if (outcome) {
        outcome.value.onlyMoved = true;
    }
    return outcome;
}

Outcome FromScan(const FeatureNode& f, const FeatureContext& context) {
    if (f.toolBodyIds.empty()) {
        return Fail("Select the surfaces of the scan");
    }
    const BodyView scan = context.findBody(f.toolBodyId);
    if (!scan.shape) {
        return Fail(BodyMissing(f.toolBodyId));
    }
    if (!kernel::IsMesh(*scan.shape)) {
        return Fail("The scan has to be a mesh");
    }
    std::vector<Shape> surfaces;
    for (const auto& id : f.toolBodyIds) {
        const BodyView body = context.findBody(id);
        if (!body.shape) {
            return Fail(BodyMissing(id));
        }
        surfaces.push_back(*body.shape);
    }
    const auto mesh = kernel::TrianglesOf(*scan.shape);
    auto joined = IsScanCover(f.text) ? FollowScan(surfaces, f.toolBodyIds, mesh, f.text)
                                      : JoinAroundScan(surfaces, mesh, {Get(f, param::kExtendBy, 1.0), Get(f, param::kGap, 0.1), f.toolBodyIds, KnownSpacesOf(f.text)});
    if (!joined) {
        return Fail(joined.error);
    }
    FeatureOutcome outcome;
    outcome.shape = joined.value.shape;
    outcome.removedBodyIds = f.toolBodyIds;
    outcome.newFaceIds = std::move(joined.value.faceNames); // So that a later fillet finds its edges when a surface changes
    outcome.newEdgeIds = std::move(joined.value.edgeNames);
    return Outcome::Success(std::move(outcome));
}

Outcome OverScan(const FeatureNode& f, const FeatureContext& context) {
    const BodyView scan = context.findBody(f.toolBodyId);
    if (!scan.shape) {
        return Fail(BodyMissing(f.toolBodyId));
    }
    if (!kernel::IsMesh(*scan.shape)) {
        return Fail("The scan has to be a mesh");
    }
    std::vector<Shape> neighbors;
    for (const auto& id : f.toolBodyIds) {
        const BodyView body = context.findBody(id);
        if (!body.shape) {
            return Fail(BodyMissing(id));
        }
        neighbors.push_back(*body.shape);
    }
    const auto fitted = FitFreeSurface(*scan.shape, f.text, neighbors,
                                       {Get(f, param::kLimit, 0.0), static_cast<scan::Meeting>(std::clamp(GetInt(f, param::kKind, 1), 0, 2)),
                                        Get(f, param::kExtendBy, -1.0)});
    return fitted ? Done(kernel::Result<Shape>::Success(fitted.value.shape)) : Fail(fitted.error);
}

} // namespace

kernel::Result<Shape> ShapeOfFitted(const FeatureNode& f) {
    kernel::FittedSurface surface;
    surface.kind = static_cast<kernel::FittedSurface::Kind>(std::clamp(GetInt(f, param::kKind, 0), 0, 4));
    surface.place = f.plane;
    if (surface.kind == kernel::FittedSurface::Kind::Plane) {
        const double offset = Get(f, param::kOffset, 0.0);
        const auto& n = f.plane.normal;
        surface.place.origin = {f.plane.origin.x + offset * n.x, f.plane.origin.y + offset * n.y, f.plane.origin.z + offset * n.z};
    }
    surface.radius = 0.5 * Get(f, param::kDiameter, 10.0);
    surface.tubeRadius = Get(f, param::kRadius, 1.0);
    surface.angleDegrees = Get(f, param::kAngleDeg, 90.0);
    surface.fromU = Get(f, param::kFromU, 0.0);
    surface.toU = Get(f, param::kToU, surface.kind == kernel::FittedSurface::Kind::Plane ? 10.0 : 360.0);
    surface.fromV = Get(f, param::kFromV, 0.0);
    surface.toV = Get(f, param::kToV, 10.0);
    surface.extend = Get(f, param::kExtendBy, 0.0);
    surface.inward = IsOn(f, param::kFlipped);
    return kernel::MakeFittedSurface(surface);
}

kernel::Result<Shape> ThroughOutline(const FeatureNode& sketch, const Shape& body) {
    const auto faces = kernel::MakeProfileFaces(ProfileOf(*sketch.sketch), sketch.plane);
    const auto box = KernelAdapter::ComputeBoundingBox(body);
    if (!faces || !box) {
        return kernel::Result<Shape>::Failure(faces ? box.error : faces.error);
    }
    const auto& [o, n, x] = sketch.plane;
    const double reach = 1.0 + 2.0 * std::hypot(box.value.SizeX(), box.value.SizeY(), box.value.SizeZ()) +
                         std::hypot(o.x - box.value.min.x, o.y - box.value.min.y, o.z - box.value.min.z);
    const auto start = kernel::TranslateShape(faces.value, {-n.x * reach, -n.y * reach, -n.z * reach});
    return start ? kernel::ExtrudeFaces(start.value, {n.x * 2 * reach, n.y * 2 * reach, n.z * 2 * reach}) : start;
}

kernel::Result<FeatureOutcome> EvaluateSurface(const FeatureNode& f, const FeatureContext& context) {
    switch (f.type) {
    case FeatureType::BoundaryPatch:
        if (!f.referenceFeatureId.empty()) {
            const auto* sketch = FindLines(f.referenceFeatureId, context);
            const auto line = sketch ? PathOf(*sketch) : kernel::Result<Shape>::Failure(SketchMissing(f.referenceFeatureId));
            return line ? Done(kernel::PatchCurve(line.value)) : Fail(line.error);
        }
        return OnEdges(f, context, [&](const Shape& body, const std::vector<int>& edges) {
            return kernel::PatchEdges(body, edges, IsOn(f, param::kTangent));
        });
    case FeatureType::ThickenFace:
        return OnFaces(f, context, [&](const Shape& body, const std::vector<int>& faces) {
            const double thickness = Get(f, param::kThickness, 2.5);
            return kernel::ThickenFaces(body, faces, IsOn(f, param::kFlipped) ? -thickness : thickness,
                                        IsOn(f, param::kSymmetric));
        });
    case FeatureType::OffsetSurface:
        return OnFaces(f, context, [&](const Shape& body, const std::vector<int>& faces) {
            return kernel::OffsetFaces(body, faces, Get(f, param::kDistance, 5.0));
        });
    case FeatureType::ExtendEdges:
        return OnEdges(f, context, [&](const Shape& body, const std::vector<int>& edges) {
            return kernel::ExtendAtEdges(body, edges, Get(f, param::kDistance, 5.0));
        });
    case FeatureType::RuledSurface: return Ruled(f, context);
    case FeatureType::TrimSurface: return Trim(f, context);
    case FeatureType::ReplaceFace: return Replace(f, context);
    case FeatureType::BlendSurface: return Blend(f, context);
    case FeatureType::MatchSurface: return Match(f, context);
    case FeatureType::HealSurfaces: return Heal(f, context);
    case FeatureType::ControlPoints:
        return OnFaces(f, context, [&](const Shape& body, const std::vector<int>& faces) {
            const auto borders = std::clamp(GetInt(f, param::kBorders, static_cast<int>(kernel::BorderHold::InPlace)), 0, 3);
            return kernel::MoveControlPoints(
                body, faces.front(),
                {GetInt(f, param::kPointsAcross, 6), GetInt(f, param::kPointsAlong, 6), static_cast<kernel::BorderHold>(borders)}, f.pointMoves);
        });
    case FeatureType::FittedSurface: return Done(ShapeOfFitted(f));
    case FeatureType::ScanSolid: return FromScan(f, context);
    case FeatureType::FreeSurface: return OverScan(f, context);
    case FeatureType::Untrim: return UndoTrim(f, context);
    case FeatureType::Unstitch: return TakeApart(f, context);
    case FeatureType::ReverseNormal: return Reverse(f, context);
    default: return Fail("Not a surface operation");
    }
}

} // namespace spark3d::document
