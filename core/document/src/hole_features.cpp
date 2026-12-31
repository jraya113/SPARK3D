#include "feature_evaluators.hpp"

#include "thread_holes.hpp"

#include "spark3d/document/hole_place.hpp"
#include "spark3d/generators/threads.hpp"
#include "spark3d/kernel/helical_features.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <cmath>
#include <map>
#include <optional>
#include <utility>
#include <vector>

namespace spark3d::document::evaluate {

namespace {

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
        const auto target = FindTargetFace(context, f.targetBodyId, f.targetFaceId, false);
        if (!target.face) {
            return Out::Failure(target.error);
        }
        const bool isFlat = target.face->info.surfaceType == kernel::FaceSurfaceType::Plane;
        const auto plane = isFlat ? kernel::Result<Plane3>::Success(PlacePlaneOf(target.face->info, f.placedFromArea))
                                  : PlaneOnRoundFace(*target.body.shape, target.face->currentIndex, Get(f, param::kAngleDeg, 0.0));
        if (!plane) {
            return Out::Failure(plane.error);
        }
        const auto at = PlaceHole(f, target.body, plane.value);
        return at ? Out::Success({{at.value, plane.value.normal * -1.0}}) : Out::Failure(at.error);
    }
    const auto* sketch = FindReference(f, context, FeatureType::Sketch);
    if (!sketch) {
        return Out::Failure(SketchMissing(f.referenceFeatureId));
    }
    const auto places = MarkedPlaces(*sketch->sketch);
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

} // namespace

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
    if (kind < 0 || kind > kSpotfaceHole) {
        return Fail("Unknown hole type");
    }
    kernel::HoleSpec spec;
    spec.type = kind == kSpotfaceHole ? kernel::HoleType::Counterbore : static_cast<kernel::HoleType>(kind);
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
    const bool tapped = spec.type != kernel::HoleType::Clearance && GetInt(f, param::kTapped, 0) != 0;
    const double pitch = Get(f, param::kPitch, 1.0);
    const double threadDepth = Get(f, param::kThreadDepth, 0.0);
    const double widest = spec.diameter; // Of the hole or its thread
    if (tapped && GetInt(f, param::kTaperThread, 0) != 0) {
        // The diameter is that of the hole at the face. The thread is a note.
        if (GetInt(f, param::kModeled, 0) != 0) {
            return Fail("A thread with a taper cannot be cut into the solid. The hole gets the right taper without it");
        }
        spec.taperDepth = threadDepth > 0.0 ? threadDepth : spec.throughAll ? 1.0e4 : spec.depth;
        if (threadDepth < 0.0 || (!spec.throughAll && threadDepth > spec.depth + kTolerance)) {
            return Fail("The thread is deeper than the hole");
        }
    } else if (tapped) {
        if (pitch <= 0.0 || pitch > 0.35 * spec.diameter) {
            return Fail("The thread pitch does not fit the thread diameter");
        }
        if (threadDepth < 0.0 || (!spec.throughAll && threadDepth > spec.depth + kTolerance)) {
            return Fail("The thread is deeper than the hole");
        }
        spec.diameter = generators::TapDrill(spec.diameter, pitch);
    }
    const double headDiameter = Get(f, param::kHeadDiameter, spec.diameter * 2.0);
    if ((spec.type == kernel::HoleType::Counterbore || spec.type == kernel::HoleType::Countersink) &&
        headDiameter <= widest) {
        return Fail("The head diameter must be larger than the hole diameter");
    }
    spec.cboreDiameter = headDiameter;
    spec.cboreDepth = Get(f, param::kHeadDepth, spec.diameter);
    if (kind == kSpotfaceHole) {
        spec.depth += spec.cboreDepth;
    }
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
    if (!drilled) {
        return Fail(drilled.error);
    }
    Shape made = drilled.value;
    std::vector<ToolStep> steps{{kernel::BooleanOp::Cut, removed}};
    if (tapped && GetInt(f, param::kModeled, 0) != 0) {
        const auto threaded = ThreadHoles(made, specs, pitch, threadDepth, GetInt(f, param::kLeftHanded, 0) != 0, history, &steps);
        if (!threaded) {
            return Fail(threaded.error);
        }
        if (steps.size() < 2) {
            return Fail("The hole is too short for a thread");
        }
        made = threaded.value;
    }
    auto outcome = Done(kernel::Result<Shape>::Success(made), std::move(history));
    outcome.value.steps = std::move(steps);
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

} // namespace spark3d::document::evaluate
