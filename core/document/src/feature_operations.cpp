#include "feature_operations.hpp"

#include "joint_origin.hpp"
#include "face_edit_operations.hpp"
#include "feature_support.hpp"
#include "frame_features.hpp"
#include "generated_features.hpp"
#include "lightweight_features.hpp"
#include "mesh_operations.hpp"
#include "mold_features.hpp"
#include "molded_features.hpp"
#include "plastic_features.hpp"
#include "print_features.hpp"
#include "part_commands.hpp"
#include "rocket_features.hpp"
#include "route_features.hpp"
#include "space_sketch_features.hpp"

#include "sheet_metal_features.hpp"
#include "spark3d/assembly/assembly_engine.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/hole_place.hpp"
#include "spark3d/generators/threads.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/kernel/helical_features.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/kernel/sketch_profile.hpp"
#include "spark3d/kernel/solid_features.hpp"
#include "spark3d/kernel/solid_options.hpp"
#include "spark3d/document/route_lines.hpp"
#include "spark3d/kernel/surface_features.hpp"
#include "surface_operations.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>
#include <optional>

namespace spark3d::document {

namespace {

using namespace support;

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

/// A piece of the wall of a hole, in the direction of the drill.
struct HoleWall {
    int faceIndex = 0;
    double start = 0.0;
    double length = 0.0;
    bool isAlong = true; // Its axis points the way of the drill
};

/// The pieces of the wall of `hole`. There are several when it goes through a gap.
std::vector<HoleWall> WallsOf(const Shape& body, const kernel::HoleSpec& hole) {
    const Vec3 into = UnitOr(hole.axis.direction, {0, 0, -1});
    std::vector<HoleWall> walls;
    const auto faces = KernelAdapter::EnumerateFaces(body);
    for (std::size_t i = 0; i < faces.size(); ++i) {
        if (faces[i].surfaceType != kernel::FaceSurfaceType::Cylinder) {
            continue;
        }
        const auto wall = kernel::DescribeCylinderFace(body, static_cast<int>(i));
        if (!wall || std::abs(wall.value.radius - 0.5 * hole.diameter) > kTolerance) {
            continue;
        }
        const double lean = Dot(wall.value.axis.direction, into);
        const Vec3 from = wall.value.axis.origin - hole.axis.origin;
        const double along = Dot(from, into);
        if (std::abs(std::abs(lean) - 1.0) > kTolerance || Length(from - into * along) > 10.0 * kTolerance) {
            continue;
        }
        walls.push_back({static_cast<int>(i), lean > 0.0 ? along : along - wall.value.length, wall.value.length, lean > 0.0});
    }
    return walls;
}

/// Cuts threads into the walls of new holes and adds what they took away to `steps`. A `depth` of 0
/// threads all of each hole.
kernel::Result<Shape> ThreadHoles(const FeatureNode& f, Shape body, const std::vector<kernel::HoleSpec>& holes,
                                  double pitch, double depth, kernel::TopologyHistory& history,
                                  std::vector<ToolStep>& steps) {
    for (const auto& hole : holes) {
        for (const auto& wall : WallsOf(body, hole)) {
            const double length = depth > 0.0 ? std::min(wall.length, depth - wall.start) : wall.length;
            if (length < pitch) {
                continue;
            }
            // Every cut numbers the faces anew.
            const auto now = WallsOf(body, hole);
            const auto same = std::find_if(now.begin(), now.end(), [&](const auto& other) {
                return std::abs(other.start - wall.start) < 1.0e-4 && std::abs(other.length - wall.length) < 1.0e-4;
            });
            if (same == now.end()) {
                continue;
            }
            kernel::ThreadCut cut;
            cut.faceIndex = same->faceIndex;
            cut.pitch = pitch;
            cut.length = length;
            cut.fromFarEnd = !same->isAlong;
            cut.leftHanded = GetInt(f, param::kLeftHanded, 0) != 0;
            kernel::TopologyHistory cutHistory;
            Shape groove;
            const auto threaded = kernel::CutThread(body, cut, &cutHistory, &groove);
            if (!threaded) {
                return threaded;
            }
            body = threaded.value;
            history = kernel::JoinHistories(history, cutHistory);
            steps.push_back({kernel::BooleanOp::Cut, groove});
        }
    }
    return kernel::Result<Shape>::Success(body);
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
        const auto threaded = ThreadHoles(f, made, specs, pitch, threadDepth, history, steps);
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

// --- Repeating ---

struct Motion {
    std::function<kernel::Result<Shape>(const Shape&)> move;
    std::optional<Plane3> to{}; // Where it brings the origin and the axes of the model. None for a mirror

    explicit operator bool() const { return static_cast<bool>(move); }
    kernel::Result<Shape> operator()(const Shape& shape) const { return move(shape); }
};

constexpr int kMostCopies = 2000;

/// Adds a moved copy for each motion: of the features in f.referenceFeatureIds, or without any, of
/// the whole body.
/// `numbers` are those of the motions as PatternCopy counts them. Without any, they count from 1.
Outcome RepeatShapes(const FeatureNode& f, const FeatureContext& context, const std::vector<Motion>& allMotions,
                     const std::vector<int>& numbers) {
    std::vector<Motion> motions; // An empty one stands for a copy that is left out
    bool any = false;
    for (std::size_t i = 0; i < allMotions.size(); ++i) {
        const int number = i < numbers.size() ? numbers[i] : PatternCopy(static_cast<int>(i) + 1);
        const bool skipped = std::find(f.skippedCopies.begin(), f.skippedCopies.end(), number) != f.skippedCopies.end();
        motions.push_back(skipped ? Motion() : allMotions[i]);
        any = any || !skipped;
    }
    if (!allMotions.empty() && !any) {
        return Fail("Every copy is left out. Keep at least one");
    }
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
            if (!motion) {
                outcome.copies.emplace_back();
                continue;
            }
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
            if (!motion) {
                continue;
            }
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

/// The copies, and where they are, for assemblies that follow the pattern.
Outcome Repeat(const FeatureNode& f, const FeatureContext& context, const std::vector<Motion>& motions,
               const std::vector<int>& numbers = {}) {
    auto outcome = RepeatShapes(f, context, motions, numbers);
    if (outcome) {
        for (std::size_t i = 0; i < motions.size(); ++i) {
            const int number = i < numbers.size() ? numbers[i] : PatternCopy(static_cast<int>(i) + 1);
            if (motions[i].to && std::find(f.skippedCopies.begin(), f.skippedCopies.end(), number) == f.skippedCopies.end()) {
                outcome.value.frames.push_back(*motions[i].to);
            }
        }
    }
    return outcome;
}

Motion Shift(const Vec3& by) {
    return {[by](const Shape& shape) { return kernel::TranslateShape(shape, by); }, Plane3{by}};
}

/// `v` turned around `axis`, which has the length 1
Vec3 Turned(const Vec3& v, const Vec3& axis, double angleDeg) {
    const double c = std::cos(angleDeg / kDegrees);
    const double s = std::sin(angleDeg / kDegrees);
    return v * c + Cross(axis, v) * s + axis * (Dot(axis, v) * (1.0 - c));
}

/// A turn around `axis`, and then a move
Motion TurnAndShift(const Axis3& axis, double angleDeg, const Vec3& by) {
    const Vec3 a = UnitOr(axis.direction, {0, 0, 1});
    const auto turned = [&](const Vec3& v) { return Turned(v, a, angleDeg); };
    const Plane3 to{axis.origin + turned(axis.origin * -1.0) + by, turned({0, 0, 1}), turned({1, 0, 0})};
    return {[axis, angleDeg, by](const Shape& shape) {
                const auto moved = kernel::RotateShape(shape, axis, angleDeg);
                return moved && Length(by) > 0.0 ? kernel::TranslateShape(moved.value, by) : moved;
            },
            to};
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

/// How many of the copies in a row lie before the original.
int CopiesBefore(int count, bool bothSides) {
    return bothSides ? (count - 1) / 2 : 0;
}

/// How many steps a copy is away from the original. Those after it count first, so that the numbers of
/// the copies stay the same when some move to the other side.
int PlaceOfCopy(int copy, int before) {
    return copy <= 2 * before ? (copy % 2 == 1 ? (copy + 1) / 2 : -copy / 2) : copy - before;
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
    const auto steps = [&f](int count, const char* spacing, const char* total) {
        const double value = Get(f, spacing, 50.0);
        return GetInt(f, total, 0) != 0 && count > 1 ? value / (count - 1) : value;
    };
    const Vec3 stepX = first.value * steps(countX, param::kSpacingX, param::kTotal);
    const Vec3 stepY = second.value * steps(countY, param::kSpacingY, param::kTotal2);
    const int beforeX = CopiesBefore(countX, GetInt(f, param::kBothSides, 0) != 0);
    const int beforeY = CopiesBefore(countY, GetInt(f, param::kBothSides2, 0) != 0);
    std::vector<Motion> motions;
    std::vector<int> numbers;
    for (int j = 0; j < countY; ++j) {
        for (int i = 0; i < countX; ++i) {
            if (i + j > 0) {
                motions.push_back(Shift(stepX * PlaceOfCopy(i, beforeX) + stepY * PlaceOfCopy(j, beforeY)));
                numbers.push_back(PatternCopy(i, j));
            }
        }
    }
    return Repeat(f, context, motions, numbers);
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
    const bool fullTurn = std::abs(std::abs(total) - 360.0) < kTolerance;
    const double step = GetInt(f, param::kTotal, 1) == 0 ? total : total / (fullTurn ? count : count - 1);
    const int before = CopiesBefore(count, GetInt(f, param::kBothSides, 0) != 0);
    std::vector<Motion> motions;
    for (int i = 1; i < count; ++i) {
        motions.push_back(TurnAndShift(axis.value, step * PlaceOfCopy(i, before), {}));
    }
    return Repeat(f, context, motions);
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

namespace {

/// The line around which a tool is round, such as that of a drill. None when it is not.
std::optional<Axis3> RoundAxisOf(const Shape& tool) {
    const auto faces = KernelAdapter::EnumerateFaces(tool);
    std::optional<Axis3> axis;
    const auto isOnAxis = [&axis](const Vec3& p) { return Length(Cross(p - axis->origin, axis->direction)) < 1.0e-4; };
    for (const auto& face : faces) {
        if (face.surfaceType != kernel::FaceSurfaceType::Cylinder) {
            continue;
        }
        const auto cylinder = kernel::DescribeCylinderFace(tool, face.index);
        if (!cylinder) {
            return std::nullopt;
        }
        const Vec3 along = UnitOr(cylinder.value.axis.direction, {0, 0, 1});
        if (!axis) {
            axis = Axis3{cylinder.value.axis.origin, along};
        } else if (!isOnAxis(cylinder.value.axis.origin) || Length(Cross(along, axis->direction)) > 1.0e-6) {
            return std::nullopt;
        }
    }
    const bool isRound = axis && std::all_of(faces.begin(), faces.end(), [&](const auto& face) {
                             return face.surfaceType == kernel::FaceSurfaceType::Cylinder ||
                                    (face.surfaceType == kernel::FaceSurfaceType::Plane ? Length(Cross(face.normal, axis->direction)) < 1.0e-6 : isOnAxis(face.centroid));
                         });
    return isRound ? axis : std::nullopt;
}

/// A screw is not mirrored: it moves to the other hole. Mirroring twice, once at a plane through the
/// middle of the hole, is such a move, and the hole itself looks the same in that plane.
Plane3 MoveToMirrored(const Axis3& hole, const Plane3& mirror) {
    const Vec3 n = UnitOr(mirror.normal, {0, 0, 1});
    const Vec3 across = n - hole.direction * Dot(n, hole.direction);
    const Vec3 own = UnitOr(across, AnyPerpendicular(hole.direction)); // Beside the hole this gives a move without a turn.
    const auto turned = [&](const Vec3& v) {
        const Vec3 once = v - own * (2.0 * Dot(v, own));
        return once - n * (2.0 * Dot(once, n));
    };
    const Vec3 once = own * (2.0 * Dot(hole.origin, own)); // Where the first one brings the origin
    return {once - n * (2.0 * Dot(once - mirror.origin, n)), turned({0, 0, 1}), turned({1, 0, 0})};
}

Outcome Mirror(const FeatureNode& f, const FeatureContext& context) {
    const auto plane = ToolPlane(f, context, StandardPlane::YZ);
    if (!plane) {
        return Fail(plane.error);
    }
    auto outcome = Repeat(f, context, {Motion{[&](const Shape& shape) { return KernelAdapter::MirrorShape(shape, plane.value); }}});
    if (outcome && !context.targetIsComponent) {
        for (const auto& id : f.referenceFeatureIds) {
            Plane3 to{{}, {}, {}};
            const auto steps = context.stepsOf(id);
            if (steps && steps.value.size() == 1) {
                if (const auto axis = RoundAxisOf(steps.value.front().tool)) {
                    to = MoveToMirrored(*axis, plane.value);
                }
            }
            outcome.value.frames.push_back(to);
        }
    }
    return outcome;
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
    const auto* sketch = FindLines(f.referenceFeatureId, context);
    if (!sketch) {
        return Fail(SketchMissing(f.referenceFeatureId));
    }
    const int count = GetInt(f, param::kCount, 6);
    if (count > kMostCopies) {
        return Fail("This pattern has too many copies");
    }
    const auto path = PathOf(*sketch);
    if (!path) {
        return Fail(path.error);
    }
    const auto places = kernel::PointsAlong(path.value, count, Get(f, param::kSpacing, 0.0));
    if (!places) {
        return Fail(places.error);
    }
    const bool parallel = GetInt(f, param::kParallel, 0) != 0;
    const auto& first = places.value.front();
    std::vector<Motion> motions;
    if (!parallel && sketch->type == FeatureType::Sketch3D) {
        // In space there is no normal to turn around, so each copy turns only as far as the line bends
        // since the one before.
        std::vector<std::pair<Vec3, double>> turns;
        for (std::size_t i = 1; i < places.value.size(); ++i) {
            const Vec3& from = places.value[i - 1].direction;
            const Vec3& to = places.value[i].direction;
            turns.emplace_back(UnitOr(Cross(from, to), AnyPerpendicular(from)), AngleBetweenDeg(from, to));
            Plane3 frame{first.at * -1.0, {0, 0, 1}, {1, 0, 0}};
            for (const auto& [axis, angle] : turns) {
                frame = {Turned(frame.origin, axis, angle), Turned(frame.normal, axis, angle), Turned(frame.xDir, axis, angle)};
            }
            frame.origin = frame.origin + places.value[i].at;
            motions.push_back({[turns, at = places.value[i].at, start = first.at](const Shape& shape) {
                                   auto turned = kernel::Result<Shape>::Success(shape);
                                   for (const auto& [axis, angle] : turns) {
                                       turned = turned ? kernel::RotateShape(turned.value, {start, axis}, angle) : turned;
                                   }
                                   return turned ? kernel::TranslateShape(turned.value, at - start) : turned;
                               },
                               frame});
        }
        return Repeat(f, context, motions);
    }
    const Vec3 normal = sketch->plane.normal;
    for (std::size_t i = 1; i < places.value.size(); ++i) {
        const auto& place = places.value[i];
        const double angle = parallel ? 0.0
                                      : std::atan2(Dot(Cross(first.direction, place.direction), normal),
                                                   Dot(first.direction, place.direction)) * kDegrees;
        motions.push_back(TurnAndShift({first.at, normal}, angle, place.at - first.at));
    }
    return Repeat(f, context, motions);
}

/// Copies of a placed part at every place of a pattern that another placed part has inside.
Outcome PatternFollow(const FeatureNode& f, const FeatureContext& context) {
    if (!context.targetIsComponent) {
        return Fail("Only a placed part can follow the pattern of another one");
    }
    const auto holder = ComponentOfBody(context.earlierFeatures, f.toolBodyId);
    if (!holder.component || holder.pattern || !holder.component->component) {
        return Fail("Select a placed part that has a pattern");
    }
    const auto& part = *holder.component->component;
    const auto pattern = std::find_if(part.patterns.begin(), part.patterns.end(), [&](const auto& each) { return each.id == f.sourceId; });
    if (pattern == part.patterns.end()) {
        return Fail(part.name + " no longer has the pattern that the copies follow");
    }
    std::vector<Plane3> places{holder.component->plane};
    for (const auto& frame : pattern->places) {
        places.push_back(FromPlace(holder.component->plane, frame));
    }
    const int seed = GetInt(f, param::kCopyNumber, 1) - 1;
    if (seed < 0 || seed >= static_cast<int>(places.size())) {
        return Fail("The pattern has only " + std::to_string(places.size()) + " places");
    }
    std::vector<Motion> motions;
    for (int i = 0; i < static_cast<int>(places.size()); ++i) {
        if (i != seed) {
            const auto to = MotionBetween(places[static_cast<std::size_t>(seed)], places[static_cast<std::size_t>(i)]);
            motions.push_back({[to](const Shape& shape) { return kernel::PlaceCopy(shape, to); }, to});
        }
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

const FeatureNode* SketchOf(const FeatureNode& f, const FeatureContext& context) {
    return FindReference(f, context, FeatureType::Sketch);
}

} // namespace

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

bool MakesSurface(const FeatureNode& f) {
    return GetInt(f, param::kSurface, 0) != 0;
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

/// The sketch goes through all of the bodies, or as deep as kDistance says when that is not 0. A body that it
/// does not meet stays as it is.
Outcome CutParts(const FeatureNode& f, const FeatureContext& context) {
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
                return Fail("Edge not found: '" + id + "'");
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

Outcome Draft(const FeatureNode& f, const FeatureContext& context) {
    const BodyView body = context.findBody(f.targetBodyId);
    if (!body.shape) {
        return Fail(BodyMissing(f.targetBodyId));
    }
    kernel::DraftSpec spec;
    const auto kind = static_cast<DraftKind>(GetInt(f, param::kKind, 0));
    if (kind == DraftKind::FromBase) {
        const auto bounds = KernelAdapter::ComputeBoundingBox(*body.shape);
        if (!bounds) {
            return Fail(bounds.error);
        }
        const Vec3 pull = AxisDirection(GetInt(f, param::kAxis, static_cast<int>(StandardAxis::Z)));
        spec.neutralPlane = {bounds.value.min, pull, AnyPerpendicular(pull)};
    } else {
        const auto plane = ToolPlane(f, context, StandardPlane::XY);
        if (!plane) {
            return Fail(plane.error);
        }
        spec.neutralPlane = plane.value;
        spec.neutralPlane.origin = plane.value.origin + plane.value.normal * Get(f, param::kOffset, 0.0);
        if (GetInt(f, param::kFlipped, 0) != 0) {
            spec.neutralPlane.normal = plane.value.normal * -1.0;
        }
    }
    spec.pullDirection = spec.neutralPlane.normal;
    spec.angleDegrees = Get(f, param::kAngleDeg, 3.0);
    if (kind == DraftKind::BothSides) {
        spec.angleBehindDegrees = Get(f, param::kAngle2Deg, spec.angleDegrees);
        if (spec.angleBehindDegrees == 0.0) {
            return Fail("The faces need an angle on both sides. Select one side only instead");
        }
    }
    std::vector<std::string> ids = f.targetFaceIds;
    if (!f.targetFaceId.empty()) {
        ids.push_back(f.targetFaceId);
    }
    if (ids.empty()) {
        return Fail("Select a face first");
    }
    for (const auto& id : ids) {
        const auto target = FindTargetFace(context, f.targetBodyId, id, false);
        if (!target.face) {
            return Fail(target.error);
        }
        if (target.face->info.surfaceType == kernel::FaceSurfaceType::Plane &&
            std::abs(Dot(spec.pullDirection, target.face->info.normal)) > 0.999) {
            return Fail("The face is at a right angle to the pull direction, so it cannot be drafted. "
                        "Select a side face or another direction");
        }
        spec.faceIndices.push_back(target.face->currentIndex);
    }

    kernel::TopologyHistory history;
    const auto drafted = KernelAdapter::ApplyDraft(*body.shape, spec, &history);
    if (drafted && std::abs(Volume(drafted.value) - Volume(*body.shape)) <= kTolerance) {
        const auto same = kernel::KernelAdapter::ComputeSurfaceArea(*body.shape);
        const auto now = kernel::KernelAdapter::ComputeSurfaceArea(drafted.value);
        if (!same || !now || std::abs(same.value - now.value) <= kTolerance) {
            return Fail("The draft does not change the body");
        }
    }
    return Done(drafted, std::move(history));
}

Outcome SplitFace(const FeatureNode& f, const FeatureContext& context) {
    const BodyView body = context.findBody(f.targetBodyId);
    if (!body.shape) {
        return Fail(BodyMissing(f.targetBodyId));
    }
    std::vector<int> faces;
    for (const auto& id : f.targetFaceIds) {
        const auto target = FindTargetFace(context, f.targetBodyId, id, false);
        if (!target.face) {
            return Fail(target.error);
        }
        faces.push_back(target.face->currentIndex);
    }
    if (faces.empty()) {
        return Fail("Select the faces to split");
    }
    kernel::Result<Shape> sheet;
    if (const auto* sketch = f.toolFaceId.empty() ? SketchOf(f, context) : nullptr) {
        sheet = kernel::SheetOfCurves(ProfileOf(*sketch->sketch), sketch->plane, *body.shape);
    } else {
        auto plane = ToolPlane(f, context, StandardPlane::XY);
        if (!plane) {
            return Fail(plane.error);
        }
        plane.value.origin = plane.value.origin + plane.value.normal * Get(f, param::kOffset, 0.0);
        sheet = kernel::SheetOfPlane(plane.value, *body.shape);
    }
    if (!sheet) {
        return Fail(sheet.error);
    }
    kernel::TopologyHistory history;
    const auto divided = KernelAdapter::SplitFaces(*body.shape, faces, sheet.value, &history);
    return Done(divided, std::move(history));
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
        if (GetInt(f, param::kFreeAxis, 0) != 0) {
            axis.value.direction = f.direction;
        }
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
    Plane3 plane = PlacePlaneOf(target.face->info, f.placedFromArea);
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

// --- Surfaces ---

/// Covers a whole face. Without one, the feature names the edges.
Outcome Patch(const FeatureNode& f, const FeatureContext& context) {
    if (f.targetFaceId.empty()) {
        return EvaluateSurface(f, context);
    }
    const auto target = FindTargetFace(context, f.targetBodyId, f.targetFaceId, false);
    if (!target.face) {
        return Fail(target.error);
    }
    const auto face = KernelAdapter::GetFaceSubShape(*target.body.shape, target.face->currentIndex);
    const auto loop = face ? kernel::OuterBoundary(face.value) : face;
    return loop ? Done(KernelAdapter::BoundaryPatch({loop.value})) : Fail(loop.error);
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

Outcome Place(const FeatureNode& f, const FeatureContext& context) {
    for (const auto& id : f.toolBodyIds) {
        if (!context.findBody(id).shape) {
            return Fail(BodyMissing(id));
        }
    }
    if (!f.component) {
        return Fail("The component has no part file");
    }
    if (f.component->isEmpty) {
        return Outcome::Success({}); // It was made here and has no bodies yet.
    }
    if (f.component->shape.IsNull()) {
        return Fail(f.component->error);
    }
    auto placed = Done(context.placed ? kernel::Result<kernel::Shape>::Success(context.placed) : kernel::PlaceCopy(f.component->shape, f.plane));
    if (placed) {
        placed.value.faceIds = &f.component->faceIds;
        placed.value.edgeIds = &f.component->edgeIds;
        placed.value.removedBodyIds = f.toolBodyIds;
    }
    return placed;
}

/// The item of the file that a derived feature takes, or why it is not there.
template <typename Item>
kernel::Result<const Item*> FindSource(const FeatureNode& f, const std::vector<Item> ComponentPart::* items, const char* what) {
    using Out = kernel::Result<const Item*>;
    if (!f.component) {
        return Out::Failure("It is not known which file this comes from");
    }
    const auto& all = (*f.component).*items;
    const auto found = std::find_if(all.begin(), all.end(), [&](const Item& item) { return item.id == f.sourceId; });
    if (found != all.end()) {
        return Out::Success(&*found);
    }
    return Out::Failure(IsUsable(*f.component) ? f.component->name + " no longer has this " + what : f.component->error);
}

Outcome Derive(const FeatureNode& f) {
    const auto body = FindSource(f, &ComponentPart::bodies, "body");
    if (!body) {
        return Fail(body.error);
    }
    FeatureOutcome outcome;
    outcome.shape = body.value->shape;
    outcome.faceIds = &body.value->faceIds;
    outcome.edgeIds = &body.value->edgeIds;
    return Outcome::Success(std::move(outcome));
}

Outcome CheckDerivedParameters(const FeatureNode& f) {
    if (!f.component || !IsUsable(*f.component)) {
        return Fail(f.component ? f.component->error : "It is not known which file this comes from");
    }
    for (const auto& [name, source] : f.derivedParameters) {
        if (!f.component->parameters.contains(source)) {
            return Fail(f.component->name + " no longer has the parameter " + source + ". " + name + " keeps its last value");
        }
    }
    return Outcome::Success({});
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
