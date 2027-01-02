#include "feature_evaluators.hpp"

#include "part_commands.hpp"
#include "space_sketch_features.hpp"

#include "spark3d/kernel/helical_features.hpp"
#include "spark3d/kernel/sketch_profile.hpp"
#include "spark3d/kernel/solid_features.hpp"
#include "spark3d/kernel/solid_options.hpp"
#include "spark3d/kernel/surface_features.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::document::evaluate {

namespace {

/// The sketches at the end of f.referenceFeatureIds that are guide rails, as wires.
kernel::Result<std::vector<Shape>> RailsOf(const FeatureNode& f, const FeatureContext& context) {
    using Out = kernel::Result<std::vector<Shape>>;
    const auto count = static_cast<std::size_t>(std::max(0, GetInt(f, param::kRails, 0)));
    if (count > f.referenceFeatureIds.size()) {
        return Out::Failure("Select the sketch of the guide rail");
    }
    std::vector<Shape> rails;
    for (std::size_t i = f.referenceFeatureIds.size() - count; i < f.referenceFeatureIds.size(); ++i) {
        const auto* sketch = FindLines(f.referenceFeatureIds[i], context);
        if (!sketch) {
            return Out::Failure(SketchMissing(f.referenceFeatureIds[i]));
        }
        const auto wire = PathOf(*sketch);
        if (!wire) {
            return Out::Failure("A guide rail must be one connected line without branches");
        }
        rails.push_back(wire.value);
    }
    return Out::Success(std::move(rails));
}

} // namespace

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

Outcome SweepSketch(const FeatureNode& f, const FeatureContext& context) {
    const auto* sketch = SketchOf(f, context);
    if (!sketch) {
        return Fail(SketchMissing(f.referenceFeatureId));
    }
    const auto rails = RailsOf(f, context);
    if (!rails) {
        return Fail(rails.error);
    }
    if (rails.value.size() > 1) {
        return Fail("A sweep follows one guide rail only");
    }
    kernel::Result<Shape> path;
    if (f.referenceFeatureIds.size() > rails.value.size()) {
        const auto* line = FindLines(f.referenceFeatureIds.front(), context);
        if (!line) {
            return Fail(SketchMissing(f.referenceFeatureIds.front()));
        }
        path = PathOf(*line);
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
                return Fail(EdgeMissing(id));
            }
            edges.push_back(it->currentIndex);
        }
        path = kernel::MakePathFromEdges(*body.shape, edges);
    }
    if (!path) {
        return Fail(path.error);
    }
    const auto orientation = GetInt(f, param::kParallel, 0) != 0 ? kernel::SweepOrientation::Parallel
                                                                 : kernel::SweepOrientation::FollowPath;
    kernel::SweepSpec spec;
    spec.twistDegrees = Get(f, param::kTwistDeg, 0.0);
    spec.taperDegrees = Get(f, param::kTaperDeg, 0.0);
    spec.scaleToRail = GetInt(f, param::kScaleToRail, 0) != 0;
    spec.rail = rails.value.empty() ? Shape{} : rails.value.front();
    spec.law = {f.law, GetInt(f, param::kLawStraight, 0) != 0};
    const bool isPlain = rails.value.empty() && spec.twistDegrees == 0.0 && spec.taperDegrees == 0.0 && f.law.empty();
    if (!isPlain && (MakesSurface(f) || orientation == kernel::SweepOrientation::Parallel)) {
        return Fail(MakesSurface(f) ? "A twist, a taper and a guide rail are for solids only"
                                    : "A profile that keeps its direction cannot follow a twist, a taper or a guide rail");
    }
    if (MakesSurface(f)) {
        const auto lines = kernel::MakeLines(ProfileOf(*sketch->sketch), sketch->plane);
        return Done(lines ? kernel::SweepLines(lines.value, path.value, orientation) : lines);
    }
    const auto profile = ProfileFaces(*sketch->sketch, sketch->plane, f.areas);
    if (!profile) {
        return Fail(profile.error);
    }
    return Combine(f, context, isPlain ? kernel::SweepFaces(profile.value, path.value, orientation)
                                       : kernel::SweepFacesWith(profile.value, path.value, spec));
}

Outcome LoftSketch(const FeatureNode& f, const FeatureContext& context) {
    auto rails = RailsOf(f, context);
    if (!rails) {
        return Fail(rails.error);
    }
    kernel::LoftSpec spec;
    std::vector<Shape> sections;
    for (std::size_t i = 0; i + rails.value.size() < f.referenceFeatureIds.size(); ++i) {
        const auto& id = f.referenceFeatureIds[i];
        const auto* sketch = FindLines(id, context);
        if (!sketch) {
            return Fail(SketchMissing(id));
        }
        const auto section = LoftSectionOf(*sketch, MakesSurface(f));
        if (!section) {
            return Fail(section.error);
        }
        sections.push_back(section.value);
        if (sketch->type != FeatureType::Sketch3D) {
            (i == 0 ? spec.startNormal : spec.endNormal) = sketch->plane.normal;
        }
    }
    const auto addFace = [&](const std::string& bodyId, const std::string& faceId, kernel::LoftEnd& end) {
        const auto target = FindTargetFace(context, bodyId, faceId, true);
        if (!target.face) {
            return target.error;
        }
        end.body = *target.body.shape;
        end.face = target.face->currentIndex;
        const auto section = kernel::SectionOfFace(end);
        if (section) {
            sections.insert(&end == &spec.startFace ? sections.begin() : sections.end(), section.value);
        }
        return section.error;
    };
    if (!f.toolFaceId.empty()) {
        if (auto problem = addFace(f.toolBodyId, f.toolFaceId, spec.startFace); !problem.empty()) {
            return Fail(std::move(problem));
        }
    }
    if (!f.targetFaceId.empty()) {
        const std::string bodyId = f.toolBodyIds.empty() ? std::string() : f.toolBodyIds.front();
        if (auto problem = addFace(bodyId, f.targetFaceId, spec.endFace); !problem.empty()) {
            return Fail(std::move(problem));
        }
    }
    if (MakesSurface(f) && (!f.toolFaceId.empty() || !f.targetFaceId.empty())) {
        return Fail("A surface cannot begin or end at a face of a body");
    }
    spec.rails = std::move(rails.value);
    spec.startWeight = Get(f, param::kStartWeight, 0.0);
    spec.endWeight = Get(f, param::kEndWeight, 0.0);
    const bool isPlain = spec.rails.empty() && spec.startWeight == 0.0 && spec.endWeight == 0.0;
    if (!isPlain && (MakesSurface(f) || GetInt(f, param::kRuled, 0) != 0)) {
        return Fail("Guide rails and controlled ends are for smooth solids only");
    }
    if (!isPlain && !f.referenceFeatureId.empty()) {
        return Fail("A loft follows either a centerline or guide rails and controlled ends");
    }
    Shape centerline;
    if (!f.referenceFeatureId.empty()) {
        const auto* line = FindLines(f.referenceFeatureId, context);
        if (!line) {
            return Fail(SketchMissing(f.referenceFeatureId));
        }
        const auto path = PathOf(*line);
        if (!path) {
            return Fail(path.error);
        }
        centerline = path.value;
    }
    if (!f.matchedPlaces.empty()) {
        if (!centerline.IsNull()) {
            return Fail("Points that belong together work without a centerline");
        }
        auto matched = kernel::MatchSections(sections, f.matchedPlaces);
        if (!matched) {
            return Fail(matched.error);
        }
        sections = std::move(matched.value);
        spec.matched = true;
    }
    if (MakesSurface(f)) {
        return Done(kernel::LoftLines(sections, GetInt(f, param::kRuled, 0) != 0, centerline, spec.matched));
    }
    return Combine(f, context, !isPlain ? kernel::LoftSectionsWith(sections, spec) :
                   kernel::LoftSections(sections, GetInt(f, param::kRuled, 0) != 0, centerline, spec.matched));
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
    rib.draftDegrees = Get(f, param::kTaperDeg, 0.0);
    FeatureNode join = f;
    join.booleanOp = kernel::BooleanOp::Fuse;
    return Combine(join, context, kernel::MakeRibFromCurves(*body.shape, rib));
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
    if (f.type == FeatureType::RevolveSketch && MakesSurface(f)) {
        const auto lines = kernel::MakeLines(ProfileOf(*sketch->sketch), sketch->plane);
        return Done(lines ? kernel::RevolveLines(lines.value, axis.value, Get(f, param::kAngleDeg, 360.0)) : lines);
    }
    const auto profile = ProfileFaces(*sketch->sketch, sketch->plane, f.areas);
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
    const double height = Get(f, param::kHeight, 25.0);
    switch (static_cast<CoilMethod>(GetInt(f, param::kMethod, 0))) {
    case CoilMethod::PitchTurns: break;
    case CoilMethod::TurnsHeight: helix.pitch = helix.turns > 0.0 ? height / helix.turns : 0.0; break;
    case CoilMethod::PitchHeight: helix.turns = helix.pitch != 0.0 ? std::abs(height / helix.pitch) : 0.0; break;
    case CoilMethod::Spiral:
        helix.spiral = true;
        helix.taperDegrees = 0.0;
        break;
    default: return Fail("Unknown kind of coil");
    }
    if (!helix.spiral) {
        helix.start = {Get(f, param::kStartFade, 0.0), Get(f, param::kStartFlat, 0.0)};
        helix.end = {Get(f, param::kEndFade, 0.0), Get(f, param::kEndFlat, 0.0)};
    }
    auto made = Combine(f, context, kernel::SweepHelix(profile.value, helix));
    if (helix.spiral || f.targetBodyId.empty() || helix.turns <= 1.0) {
        return made;
    }
    // Faces that wind around many times can miss the body, or a part of it, without an error. One face for every turn
    // works, but older files know the long ones. So it only takes their place where the two differ.
    helix.divided = true;
    auto byTurns = Combine(f, context, kernel::SweepHelix(profile.value, helix));
    if (!byTurns || !made) {
        return byTurns ? byTurns : made;
    }
    const double volume = Volume(byTurns.value.shape);
    return std::abs(Volume(made.value.shape) - volume) <= 1.0e-4 * std::abs(volume) ? made : byTurns;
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
    const auto profile = ProfileFaces(*sketch->sketch, sketch->plane, f.areas);
    if (!profile) {
        return Fail(profile.error);
    }
    const bool engrave = GetInt(f, param::kEngrave, 0) != 0;
    FeatureNode change = f;
    change.booleanOp = engrave ? kernel::BooleanOp::Cut : kernel::BooleanOp::Fuse;
    return Combine(change, context,
                   kernel::MakeEmboss(profile.value, *target.body.shape, target.face->currentIndex,
                                      Get(f, param::kDepth, 1.0), engrave, Get(f, param::kTaperDeg, 0.0)));
}

} // namespace spark3d::document::evaluate
