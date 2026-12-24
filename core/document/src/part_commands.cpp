#include "part_commands.hpp"

#include "feature_support.hpp"
#include "spark3d/document/hole_place.hpp"
#include "spark3d/kernel/bend_part.hpp"
#include "spark3d/kernel/related_items.hpp"
#include "spark3d/kernel/sculpt.hpp"
#include "spark3d/kernel/sketch_profile.hpp"
#include "spark3d/kernel/solid_features.hpp"
#include "spark3d/kernel/solid_options.hpp"
#include "spark3d/kernel/surface_features.hpp"
#include "spark3d/kernel/unwrap.hpp"
#include "surface_operations.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <set>

namespace spark3d::document {

namespace {

using namespace support;
using kernel::ProfileCurve;
using kernel::SketchCurveKind;
using kernel::Vec2;

bool IsOn(const FeatureNode& f, const char* name) {
    return GetInt(f, name, 0) != 0;
}

const FeatureNode* SketchNamed(const std::string& id, const FeatureContext& context) {
    return FindActive(id, context, FeatureType::Sketch);
}

/// The places of `ids` among the faces of the target body.
kernel::Result<std::vector<int>> FacesOf(const FeatureNode& f, const FeatureContext& context, const std::vector<std::string>& ids) {
    using Out = kernel::Result<std::vector<int>>;
    std::vector<int> found;
    for (const auto& id : ids) {
        const auto target = FindTargetFace(context, f.targetBodyId, id, false);
        if (!target.face) {
            return Out::Failure(target.error);
        }
        found.push_back(target.face->currentIndex);
    }
    return Out::Success(std::move(found));
}

// --- Slot ---

Vec2 Moved(const Vec2& p, const Vec2& by, double distance) {
    return {p.u + by.u * distance, p.v + by.v * distance};
}

ProfileCurve LineOf(const Vec2& from, const Vec2& to) {
    return {SketchCurveKind::Line, {from, to}};
}
ProfileCurve ArcOf(const Vec2& center, const Vec2& from, const Vec2& to) {
    return {SketchCurveKind::Arc, {center, from, to}};
}

/// The outline that a round cutter leaves when its middle runs along the curve. Empty for a curve that
/// is too tight for it, or of another kind.
std::vector<ProfileCurve> SlotOutline(const ProfileCurve& path, double width) {
    const double half = 0.5 * width;
    const auto& p = path.points;
    switch (path.kind) {
    case SketchCurveKind::Line: {
        const double length = std::hypot(p[1].u - p[0].u, p[1].v - p[0].v);
        if (length < kTolerance) {
            return {};
        }
        const Vec2 left{-(p[1].v - p[0].v) / length, (p[1].u - p[0].u) / length};
        const Vec2 a = Moved(p[0], left, half);
        const Vec2 b = Moved(p[0], left, -half);
        const Vec2 c = Moved(p[1], left, -half);
        const Vec2 d = Moved(p[1], left, half);
        return {ArcOf(p[0], a, b), LineOf(b, c), ArcOf(p[1], c, d), LineOf(d, a)};
    }
    case SketchCurveKind::Circle:
        if (path.radius <= half + kTolerance) {
            return {};
        }
        return {{SketchCurveKind::Circle, p, path.radius + half}, {SketchCurveKind::Circle, p, path.radius - half}};
    case SketchCurveKind::Arc: {
        const double radius = std::hypot(p[1].u - p[0].u, p[1].v - p[0].v);
        if (radius <= half + kTolerance) {
            return {};
        }
        const Vec2 toStart{(p[1].u - p[0].u) / radius, (p[1].v - p[0].v) / radius};
        const Vec2 toEnd{(p[2].u - p[0].u) / radius, (p[2].v - p[0].v) / radius};
        const Vec2 startIn = Moved(p[1], toStart, -half);
        const Vec2 startOut = Moved(p[1], toStart, half);
        const Vec2 endIn = Moved(p[2], toEnd, -half);
        const Vec2 endOut = Moved(p[2], toEnd, half);
        return {ArcOf(p[0], startOut, endOut), ArcOf(p[2], endOut, endIn), ArcOf(p[0], startIn, endIn), ArcOf(p[1], startIn, startOut)};
    }
    default: return {};
    }
}

struct SlotPaths {
    std::vector<ProfileCurve> curves;
    Plane3 plane{}; // The slot goes against its normal
};
kernel::Result<SlotPaths> PathsOfSlot(const FeatureNode& f, const FeatureContext& context) {
    using Out = kernel::Result<SlotPaths>;
    if (!f.referenceFeatureId.empty()) {
        const auto* sketch = SketchNamed(f.referenceFeatureId, context);
        if (!sketch) {
            return Out::Failure(SketchMissing(f.referenceFeatureId));
        }
        SlotPaths paths{ProfileOf(*sketch->sketch), sketch->plane};
        if (paths.curves.empty()) {
            return Out::Failure("The sketch has no lines for the slots to follow");
        }
        if (IsOn(f, param::kFlipped)) { // The same plane, seen from behind
            paths.plane.normal = paths.plane.normal * -1.0;
            paths.plane.xDir = paths.plane.xDir * -1.0;
            for (auto& curve : paths.curves) {
                for (auto& p : curve.points) {
                    p.u = -p.u;
                }
                if (curve.kind == SketchCurveKind::Arc) {
                    std::swap(curve.points[1], curve.points[2]);
                }
            }
        }
        return Out::Success(std::move(paths));
    }
    const auto target = FindTargetFace(context, f.targetBodyId, f.targetFaceId, true);
    if (!target.face) {
        return Out::Failure(target.error);
    }
    Plane3 plane = PlacePlaneOf(target.face->info, f.placedFromArea);
    plane.origin = PointOnFace(f, plane);
    const double half = 0.5 * Get(f, param::kLength, 20.0);
    const double turn = Get(f, param::kTurnDeg, 0.0) / kDegrees;
    if (half <= 0.0) {
        return Out::Failure("The slot needs a length above 0");
    }
    const Vec2 along{std::cos(turn), std::sin(turn)};
    return Out::Success({{LineOf(Moved({}, along, -half), Moved({}, along, half))}, plane});
}

/// What a cutter of this width takes away along every path, from one depth to another.
kernel::Result<Shape> SlotTool(const SlotPaths& paths, double width, double from, double to) {
    using Out = kernel::Result<Shape>;
    if (width <= 0.0 || to - from <= kTolerance) {
        return Out::Failure("The width and the depth of the slot must be above 0");
    }
    Plane3 plane = paths.plane;
    plane.origin = plane.origin - plane.normal * from;
    std::vector<Shape> tools;
    for (const auto& path : paths.curves) {
        const auto outline = SlotOutline(path, width);
        if (outline.empty()) {
            return Out::Failure(path.kind == SketchCurveKind::Line || path.kind == SketchCurveKind::Arc || path.kind == SketchCurveKind::Circle
                                    ? "An arc is too tight for a slot of this width"
                                    : "A slot follows lines, arcs and circles only");
        }
        const auto face = kernel::MakeProfileFaces(outline, plane);
        const auto tool = face ? kernel::ExtrudeFaces(face.value, plane.normal * (from - to)) : face;
        if (!tool) {
            return tool;
        }
        tools.push_back(tool.value);
    }
    return kernel::UniteSolids(tools);
}

Outcome MakeSlot(const FeatureNode& f, const FeatureContext& context) {
    const BodyView body = context.findBody(f.targetBodyId);
    if (!body.shape) {
        return Fail(BodyMissing(f.targetBodyId));
    }
    const auto paths = PathsOfSlot(f, context);
    if (!paths) {
        return Fail(paths.error);
    }
    const Plane3& plane = paths.value.plane;
    const double depth = IsOn(f, param::kThroughAll) ? 1.0 + kernel::ReachAlong(*body.shape, plane.origin, plane.normal * -1.0)
                                                     : Get(f, param::kDepth, 5.0);
    const double width = Get(f, param::kWidth, 6.0);
    auto tool = SlotTool(paths.value, width, 0.0, depth);
    if (!tool) {
        return Fail(tool.error);
    }
    const auto kind = static_cast<SlotKind>(GetInt(f, param::kKind, 0));
    if (kind != SlotKind::Plain) {
        const double headWidth = Get(f, param::kHeadDiameter, 2.0 * width);
        const double headDepth = Get(f, param::kHeadDepth, 0.4 * depth);
        if (kind != SlotKind::Stepped && kind != SlotKind::TSlot) {
            return Fail("Unknown kind of slot");
        }
        if (headWidth <= width) {
            return Fail("The wide part of the slot must be wider than the rest");
        }
        if (headDepth <= 0.0 || headDepth >= depth) {
            return Fail("The wide part must be less deep than the whole slot");
        }
        const auto head = kind == SlotKind::Stepped ? SlotTool(paths.value, headWidth, 0.0, headDepth)
                                                    : SlotTool(paths.value, headWidth, depth - headDepth, depth);
        tool = head ? kernel::UniteSolids({tool.value, head.value}) : head;
    }
    FeatureNode cut = f;
    cut.booleanOp = kernel::BooleanOp::Cut;
    return Combine(cut, context, tool);
}

// --- Grill ---

} // namespace

kernel::Result<Shape> BandsOf(const FeatureNode& sketch, double width) {
    using Out = kernel::Result<Shape>;
    std::vector<Shape> bands;
    for (const auto& curve : ProfileOf(*sketch.sketch)) {
        if (curve.kind == SketchCurveKind::Circle) {
            const auto ring = kernel::MakeProfileFaces(SlotOutline(curve, width), sketch.plane);
            if (!ring) {
                return ring;
            }
            bands.push_back(ring.value);
            continue;
        }
        const auto band = kernel::WallAlongLine({curve}, sketch.plane, width, kernel::WallSide::Middle);
        if (!band) {
            return band;
        }
        bands.push_back(band.value);
    }
    return bands.empty() ? Out::Failure("A sketch of the grill has no lines") : kernel::MakeCompound(bands);
}

namespace {

/// `faces` as a body from `from` to `to` below their plane.
kernel::Result<Shape> SlabOf(const Shape& faces, const Vec3& inward, double from, double to) {
    const auto start = kernel::TranslateShape(faces, inward * from);
    return start ? kernel::ExtrudeFaces(start.value, inward * (to - from)) : start;
}

Outcome MakeGrill(const FeatureNode& f, const FeatureContext& context) {
    const auto* border = SketchNamed(f.referenceFeatureId, context);
    if (!border) {
        return Fail(SketchMissing(f.referenceFeatureId));
    }
    const BodyView body = context.findBody(f.targetBodyId);
    if (!body.shape) {
        return Fail(BodyMissing(f.targetBodyId));
    }
    const auto opening = ProfileFaces(*border->sketch, border->plane, f.areas);
    if (!opening) {
        return Fail(opening.error);
    }
    const Vec3 inward = border->plane.normal * (IsOn(f, param::kFlipped) ? 1.0 : -1.0);
    const auto wall = kernel::ExtrudeToNext(opening.value, inward, *body.shape, true);
    if (!wall) {
        return Fail(wall.error);
    }
    kernel::TopologyHistory history;
    auto made = KernelAdapter::Boolean(*body.shape, wall.value, kernel::BooleanOp::Cut, &history);
    if (!made) {
        return Fail(made.error);
    }

    // The ribs, spars and islands in turn, each with the sketch that the parameter counts.
    struct Part {
        const char* sketches;
        const char* thickness;
        const char* height;
        const char* offset;
    };
    constexpr std::array kParts{Part{param::kRibSketches, param::kThickness, param::kHeight, param::kOffset},
                                Part{param::kSparSketches, param::kThickness2, param::kHeight2, param::kOffset2},
                                Part{param::kIslandSketches, nullptr, nullptr, nullptr}};
    const double reach = 1.0 + kernel::ReachAlong(*body.shape, border->plane.origin, inward);
    std::vector<Shape> kept;
    std::size_t next = 0;
    for (const auto& part : kParts) {
        for (int i = 0; i < GetInt(f, part.sketches, 0); ++i) {
            const std::string id = next < f.referenceFeatureIds.size() ? f.referenceFeatureIds[next++] : std::string();
            const auto* sketch = SketchNamed(id, context);
            if (!sketch) {
                return Fail(SketchMissing(id));
            }
            const double thickness = part.thickness ? Get(f, part.thickness, 2.0) : 0.0;
            const double height = part.height ? Get(f, part.height, 0.0) : 0.0;
            const double offset = part.offset ? Get(f, part.offset, 0.0) : 0.0;
            if ((part.thickness && thickness <= 0.0) || height < 0.0 || offset < 0.0) {
                return Fail("The thickness of the ribs must be above 0, and their height and offset not below");
            }
            const auto flat = part.thickness ? BandsOf(*sketch, thickness) : ProfileFaces(*sketch->sketch, sketch->plane, {});
            if (!flat) {
                return Fail(flat.error);
            }
            // Without a height, a rib is as thick as the wall. With one, it can stand out behind the wall.
            const double end = height > 0.0 ? offset + height : reach;
            const auto slab = SlabOf(flat.value, inward, offset, end);
            const auto space = height > 0.0 ? SlabOf(opening.value, inward, offset, end) : wall;
            const auto inside = slab && space ? KernelAdapter::Boolean(slab.value, space.value, kernel::BooleanOp::Common) : slab;
            if (!inside || SolidCount(inside.value) == 0) {
                return Fail("The lines of a sketch do not cross the opening of the grill");
            }
            kept.push_back(inside.value);
        }
    }
    if (const double width = Get(f, param::kFrameWidth, 0.0), height = Get(f, param::kFrameHeight, 0.0); width > 0.0 && height > 0.0) {
        const auto ring = kernel::WallAroundFaces(opening.value, width, kernel::WallSide::Outside);
        const auto frame = ring ? kernel::ExtrudeFaces(ring.value, inward * -height) : ring;
        if (!frame) {
            return Fail(frame.error);
        }
        kept.push_back(frame.value);
    }
    for (const auto& part : kept) {
        kernel::TopologyHistory step;
        made = KernelAdapter::Boolean(made.value, part, kernel::BooleanOp::Fuse, &step);
        if (!made) {
            return Fail(made.error);
        }
        history = kernel::JoinHistories(history, step);
    }
    if (SolidCount(made.value) > SolidCount(*body.shape)) {
        return Fail("A part of the grill would hang free. Let its lines reach the border or another rib");
    }
    auto outcome = Done(made, std::move(history));
    outcome.value.steps = {{kernel::BooleanOp::Cut, wall.value}};
    for (const auto& part : kept) {
        outcome.value.steps.push_back({kernel::BooleanOp::Fuse, part});
    }
    return outcome;
}

// --- Rule Fillet ---

/// True for an edge that `maker` made, or that lies where one of its faces ends.
std::set<int> EdgesMadeBy(const FeatureNode& maker, const BodyView& body) {
    const bool isFirst = maker.targetBodyId.empty();
    const std::string part = "/" + maker.id + "/";
    const auto isHis = [&](const std::string& id) {
        return id.find(part) != std::string::npos || (isFirst && std::count(id.begin(), id.end(), '/') == 2);
    };
    std::set<int> found;
    for (const auto& edge : *body.edges) {
        if (isHis(edge.id)) {
            found.insert(edge.currentIndex);
        }
    }
    for (const auto& face : *body.faces) {
        if (isHis(face.id)) {
            for (const int edge : kernel::EdgesOfFace(*body.shape, face.currentIndex)) {
                found.insert(edge);
            }
        }
    }
    return found;
}

Outcome FilletByRule(const FeatureNode& f, const FeatureContext& context) {
    const BodyView body = context.findBody(f.targetBodyId);
    if (!body.shape || !body.edges || !body.faces) {
        return Fail(BodyMissing(f.targetBodyId));
    }
    std::set<int> found;
    switch (static_cast<FilletRule>(GetInt(f, param::kRule, 0))) {
    case FilletRule::WholeBody:
        for (const auto& edge : *body.edges) {
            found.insert(edge.currentIndex);
        }
        break;
    case FilletRule::Faces: {
        const auto faces = FacesOf(f, context, f.targetFaceIds);
        if (!faces) {
            return Fail(faces.error);
        }
        for (const int face : faces.value) {
            for (const int edge : kernel::EdgesOfFace(*body.shape, face)) {
                found.insert(edge);
            }
        }
        break;
    }
    case FilletRule::Features:
        for (const auto& id : f.referenceFeatureIds) {
            const auto maker = std::find_if(context.earlierFeatures.begin(), context.earlierFeatures.end(),
                                            [&](const FeatureNode& e) { return e.id == id && IsActive(e); });
            if (maker == context.earlierFeatures.end()) {
                return Fail("Feature not found: '" + id + "'");
            }
            found.merge(EdgesMadeBy(*maker, body));
        }
        break;
    default: return Fail("Unknown rule");
    }
    const auto bends = kernel::EdgeBends(*body.shape);
    const auto which = static_cast<FilletedBends>(GetInt(f, param::kWhich, 0));
    const int along = GetInt(f, param::kAlong, 0); // 0 is any direction, 1 to 3 are the axes
    std::vector<int> edges;
    for (const auto& edge : *body.edges) {
        const auto index = static_cast<std::size_t>(edge.currentIndex);
        if (!found.contains(edge.currentIndex) || index >= bends.size() || bends[index] == kernel::EdgeBend::None) {
            continue;
        }
        const bool isOutward = bends[index] == kernel::EdgeBend::Outward;
        if ((which == FilletedBends::Outward && !isOutward) || (which == FilletedBends::Inward && isOutward)) {
            continue;
        }
        if (along > 0) {
            const Vec3 way = edge.info.end - edge.info.start;
            if (edge.info.curveType != kernel::EdgeCurveType::Line || Length(Cross(way, AxisDirection(along - 1))) > 1.0e-4 * Length(way)) {
                continue;
            }
        }
        edges.push_back(edge.currentIndex);
    }
    if (edges.empty()) {
        return Fail("No edge fits this rule");
    }
    kernel::TopologyHistory history;
    const auto rounded = KernelAdapter::FilletEdges(*body.shape, edges, Get(f, param::kRadius, 1.0), &history);
    if (!rounded) {
        return Fail("The " + std::to_string(edges.size()) + " edges of this rule cannot all take this radius. " + rounded.error);
    }
    return Done(rounded, std::move(history));
}

// --- Sculpt ---

Outcome Sculpt(const FeatureNode& f, const FeatureContext& context) {
    std::vector<Shape> surfaces;
    for (const auto& id : f.toolBodyIds) {
        const BodyView surface = context.findBody(id);
        if (!surface.shape) {
            return Fail(BodyMissing(id));
        }
        surfaces.push_back(*surface.shape);
    }
    const BodyView body = context.findBody(f.targetBodyId);
    if (!f.targetBodyId.empty() && !body.shape) {
        return Fail(BodyMissing(f.targetBodyId));
    }
    // A plane reaches past everything else.
    std::vector<Shape> all = surfaces;
    if (body.shape) {
        all.push_back(*body.shape);
    }
    if (all.empty()) {
        return Fail("Select the surfaces that enclose the solid");
    }
    const auto together = kernel::MakeCompound(all);
    for (const auto& id : f.referenceFeatureIds) {
        const auto* plane = FindActive(id, context, FeatureType::WorkPlane);
        const auto place = plane ? EarlierPlane(*plane, context) : kernel::Result<Plane3>::Failure("Work plane not found: '" + id + "'");
        if (!place) {
            return Fail(place.error);
        }
        const auto sheet = kernel::SheetOfPlane(place.value, together.value);
        if (!sheet) {
            return Fail(sheet.error);
        }
        surfaces.push_back(sheet.value);
    }
    if (surfaces.empty()) {
        return Fail("Select the surfaces that enclose the solid");
    }
    auto tool = kernel::SpaceBetween(surfaces);
    if (body.shape && !tool) {
        tool = f.booleanOp == kernel::BooleanOp::Fuse ? kernel::SpaceBeside(*body.shape, surfaces)
                                                      : kernel::PiecesBehind(*body.shape, surfaces, IsOn(f, param::kFlipped));
    }
    return Combine(f, context, tool);
}

// --- Copies, bends and marks ---

Outcome CopyObject(const FeatureNode& f, const FeatureContext& context) {
    const BodyView body = context.findBody(f.targetBodyId);
    if (!body.shape) {
        return Fail(BodyMissing(f.targetBodyId));
    }
    auto faces = FacesOf(f, context, f.targetFaceIds);
    if (!faces) {
        return Fail(faces.error);
    }
    if (faces.value.empty() && !IsOn(f, param::kSurface)) {
        return Done(KernelAdapter::DeepCopy(*body.shape));
    }
    if (faces.value.empty()) {
        for (const auto& face : *body.faces) {
            faces.value.push_back(face.currentIndex);
        }
    }
    return Done(kernel::OffsetFaces(*body.shape, faces.value, 0.0));
}

Outcome BendPart(const FeatureNode& f, const FeatureContext& context) {
    const BodyView body = context.findBody(f.targetBodyId);
    if (!body.shape) {
        return Fail(BodyMissing(f.targetBodyId));
    }
    const auto* sketch = SketchNamed(f.referenceFeatureId, context);
    if (!sketch) {
        return Fail(SketchMissing(f.referenceFeatureId));
    }
    FeatureNode line = f;
    if (!f.parameters.contains(param::kAxisLine)) {
        const auto& curves = sketch->sketch->curves;
        const auto first = std::find_if(curves.begin(), curves.end(), [](const auto& c) { return c.kind == SketchCurveKind::Line; });
        if (first == curves.end()) {
            return Fail("The sketch has no line to bend the part along");
        }
        line.parameters[param::kAxisLine] = first->id;
    }
    const auto axis = SketchAxis(line, *sketch);
    if (!axis) {
        return Fail(axis.error);
    }
    kernel::BendSpec spec;
    spec.point = axis.value.origin;
    spec.line = axis.value.direction;
    spec.up = sketch->plane.normal * (IsOn(f, param::kFlipped) ? -1.0 : 1.0);
    spec.otherSide = IsOn(f, param::kOtherSide) != IsOn(f, param::kFlipped); // The moving side stays when the bend turns over
    spec.centered = IsOn(f, param::kCentered);
    spec.radius = Get(f, param::kRadius, 20.0);
    spec.angleDegrees = Get(f, param::kAngleDeg, 90.0);
    const double arc = Get(f, param::kArcLength, 30.0);
    switch (static_cast<BendMethod>(GetInt(f, param::kMethod, 0))) {
    case BendMethod::RadiusAngle: break;
    case BendMethod::RadiusLength: spec.angleDegrees = spec.radius > 0.0 ? arc / spec.radius * kDegrees : 0.0; break;
    case BendMethod::LengthAngle: spec.radius = spec.angleDegrees != 0.0 ? arc / std::abs(spec.angleDegrees / kDegrees) : 0.0; break;
    default: return Fail("Unknown way to give the bend");
    }
    kernel::TopologyHistory history;
    const auto bent = kernel::BendSolid(*body.shape, spec, &history);
    return Done(bent, std::move(history));
}

Outcome Unwrap(const FeatureNode& f, const FeatureContext& context) {
    const auto faces = FacesOf(f, context, f.targetFaceIds);
    if (!faces) {
        return Fail(faces.error);
    }
    if (faces.value.empty()) {
        return Fail("Select the faces to flatten");
    }
    const auto first = FindTargetFace(context, f.targetBodyId, f.targetFaceIds.front(), false);
    Plane3 place = PlaneOfFace(first.face->info);
    const double front = std::max(0.0, kernel::ReachAlong(*first.body.shape, place.origin, place.normal)); // Clear of the body
    place.origin = place.origin + place.normal * (front + Get(f, param::kOffset, 10.0));
    const auto flat = kernel::UnwrapFaces(*first.body.shape, faces.value, place);
    if (!flat) {
        return Fail(flat.error);
    }
    constexpr double kMostStretch = 0.5; // Half of a ball takes 0.4.
    if (flat.value.largestStretch > kMostStretch) {
        return Fail("These faces would have to stretch by " + std::to_string(std::lround(100.0 * flat.value.largestStretch)) +
                    " % to lie flat. Choose fewer faces");
    }
    return Done(kernel::Result<Shape>::Success(flat.value.shape));
}

Outcome MarkFaces(const FeatureNode& f, const FeatureContext& context) {
    const auto* sketch = SketchNamed(f.referenceFeatureId, context);
    if (!sketch) {
        return Fail(SketchMissing(f.referenceFeatureId));
    }
    const auto faces = FacesOf(f, context, f.targetFaceIds);
    if (!faces) {
        return Fail(faces.error);
    }
    if (faces.value.empty()) {
        return Fail("Select the faces to mark");
    }
    const Shape& body = *context.findBody(f.targetBodyId).shape;
    const Vec3& normal = sketch->plane.normal;
    const double front = std::max(0.0, kernel::ReachAlong(body, sketch->plane.origin, normal)) + 1.0;
    const double back = std::max(0.0, kernel::ReachAlong(body, sketch->plane.origin, normal * -1.0)) + 1.0;
    Plane3 start = sketch->plane;
    start.origin = start.origin - normal * back;
    const auto lines = kernel::MakeLines(ProfileOf(*sketch->sketch), start);
    const auto sheets = lines ? kernel::ExtrudeLines(lines.value, normal * (front + back)) : lines;
    if (!sheets) {
        return Fail(sheets.error);
    }
    kernel::TopologyHistory history;
    const auto marked = KernelAdapter::SplitFaces(body, faces.value, sheets.value, &history, true);
    return Done(marked, std::move(history));
}

/// A finish changes nothing in the shape. It only has to know its faces.
Outcome Finish(const FeatureNode& f, const FeatureContext& context) {
    if (!context.findBody(f.targetBodyId).shape) {
        return Fail(BodyMissing(f.targetBodyId));
    }
    if (const auto faces = FacesOf(f, context, f.targetFaceIds); !faces) {
        return Fail(faces.error);
    }
    const int kind = GetInt(f, param::kKind, 0);
    if (kind < 0 || kind > static_cast<int>(FinishKind::Other)) {
        return Fail("Unknown finish");
    }
    if (Get(f, param::kThickness, 0.0) < 0.0) {
        return Fail("The thickness of a coating cannot be below 0");
    }
    return Outcome::Success({});
}

Outcome Glue(const FeatureNode& f, const FeatureContext& context) {
    const BodyView body = context.findBody(f.targetBodyId);
    const BodyView other = context.findBody(f.toolBodyId);
    if (!body.shape || !other.shape) {
        return Fail(BodyMissing(body.shape ? f.toolBodyId : f.targetBodyId));
    }
    if (f.targetBodyId == f.toolBodyId) {
        return Fail("Select two different bodies");
    }
    if (f.targetFaceIds.empty()) {
        return Fail("Select the faces with glue");
    }
    const auto faces = FacesOf(f, context, f.targetFaceIds);
    if (!faces) {
        return Fail(faces.error);
    }
    const double layer = Get(f, param::kThickness, 0.1);
    if (layer < 0.0 || Get(f, param::kShearStrength, 0.0) < 0.0 || Get(f, param::kSurplus, 0.0) < 0.0) {
        return Fail("The layer, the strength and the surplus of the glue cannot be below 0");
    }
    // An assembly can move, so parts that are apart are no error. The panel tells the area.
    return Outcome::Success({});
}

/// A picture changes no shape, so this only checks it.
Outcome Decal(const FeatureNode& f, const FeatureContext& context) {
    if (!context.findBody(f.targetBodyId).shape) {
        return Fail(BodyMissing(f.targetBodyId));
    }
    const auto faces = FacesOf(f, context, f.targetFaceIds);
    if (!faces) {
        return Fail(faces.error);
    }
    if (faces.value.empty()) {
        return Fail("Select the face for the picture");
    }
    if (!f.picture || f.picture->data.empty()) {
        return Fail("Choose a picture");
    }
    if (constexpr double kLongest = 1000.0; !(f.picture->aspect > 1.0 / kLongest && f.picture->aspect < kLongest)) {
        return Fail("The picture is too long and narrow");
    }
    if (Get(f, param::kWidth, 0.0) <= 0.0) {
        return Fail("The picture needs a width above 0");
    }
    if (const double opacity = Get(f, param::kOpacity, 100.0); opacity < 0.0 || opacity > 100.0) {
        return Fail("The opacity must be between 0 and 100 percent");
    }
    return Outcome::Success({});
}

} // namespace

kernel::Result<FeatureOutcome> EvaluatePartCommand(const FeatureNode& f, const FeatureContext& context) {
    switch (f.type) {
    case FeatureType::Slot: return MakeSlot(f, context);
    case FeatureType::Grill: return MakeGrill(f, context);
    case FeatureType::RuleFillet: return FilletByRule(f, context);
    case FeatureType::Sculpt: return Sculpt(f, context);
    case FeatureType::CopyObject: return CopyObject(f, context);
    case FeatureType::BendPart: return BendPart(f, context);
    case FeatureType::Unwrap: return Unwrap(f, context);
    case FeatureType::Mark: return MarkFaces(f, context);
    case FeatureType::Finish: return Finish(f, context);
    case FeatureType::GlueJoint: return Glue(f, context);
    case FeatureType::Decal: return Decal(f, context);
    default: return Fail("Not a part command");
    }
}

} // namespace spark3d::document
