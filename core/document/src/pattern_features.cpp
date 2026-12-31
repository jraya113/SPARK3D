#include "feature_evaluators.hpp"

#include "joint_origin.hpp"
#include "space_sketch_features.hpp"
#include "surface_operations.hpp"

#include "spark3d/document/component.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/kernel/solid_features.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::document::evaluate {

namespace {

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
            // A copy that knows its original is measured and drawn faster, and is saved as a copy.
            const auto copy = motion.to ? kernel::PlaceCopy(*body.shape, *motion.to) : motion(*body.shape);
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

} // namespace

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

} // namespace spark3d::document::evaluate
