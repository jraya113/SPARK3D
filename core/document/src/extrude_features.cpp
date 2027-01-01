#include "feature_evaluators.hpp"

#include "part_commands.hpp"

#include "spark3d/document/route_lines.hpp"
#include "spark3d/kernel/body_cut.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/kernel/sketch_profile.hpp"
#include "spark3d/kernel/solid_features.hpp"
#include "spark3d/kernel/solid_options.hpp"
#include "spark3d/kernel/surface_features.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::document::evaluate {

namespace {

/// How far an extrusion through all goes.
kernel::Result<double> ReachThrough(const FeatureNode& f, const Shape& body, const Vec3& origin, const Vec3& direction) {
    const double reach = kernel::ReachAlong(body, origin, direction);
    if (reach <= kTolerance) {
        return kernel::Result<double>::Failure("The body does not lie on this side of the sketch. Try the other direction");
    }
    // A cut goes past the body, so that no thin skin can be left at its end.
    return kernel::Result<double>::Success(reach + (f.booleanOp == kernel::BooleanOp::Fuse ? 0.0 : 1.0));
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
    const auto reach = ReachThrough(f, *body.shape, origin, direction);
    return reach ? kernel::ExtrudeTapered(profile, direction * reach.value, taper) : Out::Failure(reach.error);
}

/// Both directions in one piece, so that no line is left where the halves would meet. Nothing when it has to be halves.
std::optional<kernel::Result<Shape>> ExtrudeBothWays(const FeatureNode& f, const FeatureContext& context, const Shape& profile,
                                                     const Plane3& plane, double first, double second) {
    const auto extent = static_cast<ExtrudeExtent>(GetInt(f, param::kExtent, 0));
    if (f.inTwoHalves || std::abs(Get(f, param::kTaperDeg, 0.0)) > kTolerance) {
        return std::nullopt;
    }
    if (extent == ExtrudeExtent::ThroughAll) {
        const BodyView body = context.findBody(f.targetBodyId);
        if (!body.shape) {
            return std::nullopt;
        }
        const auto up = ReachThrough(f, *body.shape, plane.origin, plane.normal);
        const auto down = ReachThrough(f, *body.shape, plane.origin, plane.normal * -1.0);
        if (!up || !down) {
            return std::nullopt;
        }
        first = up.value;
        second = down.value;
    } else if (extent != ExtrudeExtent::Distance || first <= 0.0 || second <= 0.0) {
        return std::nullopt;
    }
    const auto start = kernel::TranslateShape(profile, plane.normal * -second);
    return start ? kernel::ExtrudeTapered(start.value, plane.normal * (first + second), 0.0) : start;
}

/// The surface that the lines of a sketch leave behind on a straight way.
Outcome ExtrudeAsSurface(const FeatureNode& f, const FeatureNode& sketch) {
    if (GetInt(f, param::kExtent, 0) != static_cast<int>(ExtrudeExtent::Distance) ||
        std::abs(Get(f, param::kTaperDeg, 0.0)) > kTolerance) {
        return Fail("A surface is extruded straight to a distance");
    }
    const double distance = Get(f, param::kDistance, 10.0);
    double up = distance;
    double down = 0.0;
    switch (static_cast<ExtrudeSide>(GetInt(f, param::kSide, 0))) {
    case ExtrudeSide::AlongNormal: break;
    case ExtrudeSide::AgainstNormal: std::swap(up, down); break;
    case ExtrudeSide::BothSides: up = down = 0.5 * distance; break;
    case ExtrudeSide::TwoDistances: down = Get(f, param::kDistance2, 10.0); break;
    }
    Plane3 start = sketch.plane;
    start.origin = start.origin - start.normal * down;
    const auto lines = kernel::MakeLines(ProfileOf(*sketch.sketch), start);
    return Done(lines ? kernel::ExtrudeLines(lines.value, start.normal * (up + down)) : lines);
}

/// The plane that the extrusion starts from: the one of the sketch, or one in front of or behind it.
kernel::Result<Plane3> StartOfExtrusion(const FeatureNode& f, const FeatureContext& context, Plane3 plane) {
    using Out = kernel::Result<Plane3>;
    switch (static_cast<ExtrudeStart>(GetInt(f, param::kStart, 0))) {
    case ExtrudeStart::Sketch: return Out::Success(plane);
    case ExtrudeStart::Offset:
        plane.origin = plane.origin + plane.normal * Get(f, param::kOffset, 0.0);
        return Out::Success(plane);
    case ExtrudeStart::Face: break;
    default: return Out::Failure("Unknown start of an extrusion");
    }
    if (f.targetFaceIds.empty()) {
        return Out::Failure("Select the face where the extrusion starts");
    }
    const auto& id = f.targetFaceIds.front();
    const auto target = FindTargetFace(context, BodyOfItem(id), id, true);
    if (!target.face) {
        return Out::Failure(target.error);
    }
    const Vec3 normal = target.face->info.normal;
    if (Length(Cross(normal, plane.normal)) > 1.0e-6) {
        return Out::Failure("The face where the extrusion starts must be parallel to the sketch");
    }
    plane.origin = plane.origin + plane.normal * Dot(target.face->info.centroid - plane.origin, plane.normal);
    return Out::Success(plane);
}

/// What an extrusion moves: the areas of the sketch, or the foot of a thin wall along its lines.
kernel::Result<Shape> ExtrudedFaces(const FeatureNode& f, const SketchData& sketch, const Plane3& plane) {
    const double thickness = Get(f, param::kThickness, 0.0);
    if (thickness == 0.0) {
        return ProfileFaces(sketch, plane, f.areas);
    }
    if (std::abs(Get(f, param::kTaperDeg, 0.0)) > kTolerance) {
        return kernel::Result<Shape>::Failure("A thin wall cannot have a taper");
    }
    const auto side = static_cast<kernel::WallSide>(std::clamp(GetInt(f, param::kWallSide, 0), 0, 2));
    if (f.areas.empty() && !IsClosedProfile(sketch)) {
        return kernel::WallAlongLine(ProfileOf(sketch), plane, thickness, side);
    }
    const auto faces = ProfileFaces(sketch, plane, f.areas);
    return faces ? kernel::WallAroundFaces(faces.value, thickness, side) : faces;
}

} // namespace

Outcome ExtrudeSketch(const FeatureNode& f, const FeatureContext& context) {
    const auto* sketch = SketchOf(f, context);
    if (!sketch) {
        return Fail(SketchMissing(f.referenceFeatureId));
    }
    if (MakesSurface(f)) {
        return ExtrudeAsSurface(f, *sketch);
    }
    const auto start = StartOfExtrusion(f, context, sketch->plane);
    if (!start) {
        return Fail(start.error);
    }
    const Plane3& plane = start.value;
    const auto profile = ExtrudedFaces(f, *sketch->sketch, plane);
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
    if (const auto whole = ExtrudeBothWays(f, context, profile.value, plane, first, second)) {
        return Combine(f, context, *whole);
    }
    const auto up = oneSide(1.0, first);
    const auto down = up ? oneSide(-1.0, second) : up;
    return Combine(f, context, down ? kernel::UniteSolids({up.value, down.value}) : down);
}

/// The last kCuttingParts of the bodies pass through the others. A body that none of them meets stays as it is.
Outcome CutWithParts(const FeatureNode& f, const FeatureContext& context) {
    std::vector<std::string> ids{f.targetBodyId};
    ids.insert(ids.end(), f.toolBodyIds.begin(), f.toolBodyIds.end());
    const int count = GetInt(f, param::kCuttingParts, 0);
    if (count < 1 || static_cast<std::size_t>(count) >= ids.size()) {
        return Fail("Select the parts to cut and the parts that pass through them");
    }
    const auto firstTool = ids.end() - count;
    std::vector<Shape> tools;
    for (auto id = firstTool; id != ids.end(); ++id) {
        const BodyView tool = context.findBody(*id);
        if (!tool.shape) {
            return Fail(BodyMissing(*id));
        }
        if (std::find(ids.begin(), firstTool, *id) != firstTool) {
            return Fail("A part cannot cut itself. Select it only once");
        }
        tools.push_back(*tool.shape);
    }
    FeatureOutcome outcome;
    for (auto id = ids.begin(); id != firstTool; ++id) {
        const BodyView body = context.findBody(*id);
        if (!body.shape) {
            return Fail(BodyMissing(*id));
        }
        auto cut = kernel::CutPassages(*body.shape, tools, Get(f, param::kClearance, 0.0));
        if (!cut) {
            return Fail(cut.error);
        }
        if (cut.value.met) {
            outcome.others.push_back({*id, {}, std::move(cut.value.shape), std::move(cut.value.history)});
        }
    }
    if (outcome.others.empty()) {
        return Fail("The cutting parts do not reach into any of the parts to cut");
    }
    return Outcome::Success(std::move(outcome));
}

/// The sketch goes through all of the bodies, or as deep as kDistance says when that is not 0. A body that it
/// does not meet stays as it is.
Outcome CutParts(const FeatureNode& f, const FeatureContext& context) {
    if (f.referenceFeatureId.empty()) {
        return CutWithParts(f, context);
    }
    const auto* sketch = SketchOf(f, context);
    if (!sketch) {
        return Fail(SketchMissing(f.referenceFeatureId));
    }
    const auto faces = ProfileFaces(*sketch->sketch, sketch->plane, f.areas);
    if (!faces) {
        return Fail(faces.error);
    }
    const double distance = Get(f, param::kDistance, 0.0);
    const auto side = static_cast<ExtrudeSide>(GetInt(f, param::kSide, 0));
    if (distance < 0.0 || side < ExtrudeSide::AlongNormal || side > ExtrudeSide::BothSides) {
        return Fail("The depth of the cut cannot be below 0");
    }
    std::vector<std::string> ids{f.targetBodyId};
    ids.insert(ids.end(), f.toolBodyIds.begin(), f.toolBodyIds.end());
    FeatureOutcome outcome;
    for (const auto& id : ids) {
        const BodyView body = context.findBody(id);
        if (!body.shape) {
            return Fail(BodyMissing(id));
        }
        const auto depthOf = [&](double turn) {
            const Vec3 way = sketch->plane.normal * turn;
            double depth = side == ExtrudeSide::BothSides ? 0.5 * distance : distance;
            if (distance == 0.0) {
                depth = kernel::ReachAlong(*body.shape, sketch->plane.origin, way) + 1.0;
            }
            return depth > 1.0 || (distance > 0.0 && depth > kTolerance) ? depth : 0.0;
        };
        const auto cut = [&](double turn) {
            const double depth = depthOf(turn);
            return depth > 0.0 ? kernel::ExtrudeFaces(faces.value, sketch->plane.normal * (turn * depth)) : kernel::Result<Shape>::Success({});
        };
        std::vector<Shape> tools;
        if (const double down = depthOf(-1.0), up = depthOf(1.0); side == ExtrudeSide::BothSides && !f.inTwoHalves && up > 0.0 && down > 0.0) {
            const auto start = kernel::TranslateShape(faces.value, sketch->plane.normal * -down);
            const auto tool = start ? kernel::ExtrudeFaces(start.value, sketch->plane.normal * (up + down)) : start;
            if (!tool) {
                return Fail(tool.error);
            }
            tools.push_back(tool.value);
        }
        for (const double turn : {1.0, -1.0}) {
            if (tools.empty() && (side == ExtrudeSide::BothSides || (turn > 0.0) == (side == ExtrudeSide::AlongNormal))) {
                const auto tool = cut(turn);
                if (!tool) {
                    return Fail(tool.error);
                }
                if (!tool.value.IsNull()) {
                    tools.push_back(tool.value);
                }
            }
        }
        if (tools.empty()) {
            continue;
        }
        const auto tool = tools.size() == 1 ? kernel::Result<Shape>::Success(tools.front()) : kernel::UniteSolids(tools);
        if (!tool) {
            return Fail(tool.error);
        }
        const auto common = KernelAdapter::Boolean(*body.shape, tool.value, kernel::BooleanOp::Common);
        const auto met = common ? KernelAdapter::ComputeVolume(common.value) : kernel::Result<double>::Success(0.0);
        if (!met || met.value < 1.0e-6) {
            continue;
        }
        kernel::TopologyHistory history;
        auto left = KernelAdapter::Boolean(*body.shape, tool.value, kernel::BooleanOp::Cut, &history);
        if (!left) {
            return Fail(left.error);
        }
        outcome.others.push_back({id, {}, std::move(left.value), std::move(history)});
    }
    if (outcome.others.empty()) {
        return Fail("The sketch does not meet any of these parts. Try the other direction");
    }
    return Outcome::Success(std::move(outcome));
}

} // namespace spark3d::document::evaluate
