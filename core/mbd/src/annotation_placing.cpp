#include "spark3d/mbd/annotations.hpp"

#include "math.hpp"
#include "shown_size.hpp"
#include "size_places.hpp"
#include "spark3d/mbd/welds.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

// Where an annotation goes: the plane that it lies in, and its text beside the part.
namespace spark3d::mbd {

using namespace math;

drawing::Frame ChooseFrame(const Annotation& annotation, const PartFeatures& part, const Sight& sight) {
    const auto* size = std::get_if<Size>(&annotation.content);
    std::vector<Vec3> ways{{1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}, {0.0, 0.0, 1.0}};
    std::vector<const Feature*> features;
    for (const auto& reference : annotation.on) {
        if (const Feature* feature = part.Find(reference)) {
            features.push_back(feature);
            if (feature->shape != Feature::Shape::Other && Length(feature->direction) > 0.5) {
                ways.push_back(feature->direction);
                for (std::size_t i = 0; i < 3; ++i) {
                    if (!Parallel(ways[i], feature->direction)) {
                        ways.push_back(Unit(Cross(ways[i], feature->direction)));
                    }
                }
            }
        }
    }
    if (features.size() == 2) {
        const Vec3 between = Sub(features[1]->point, features[0]->point);
        if (size && Length(between) > 1.0e-6) { // Two axes lie in a plane of their own.
            for (std::size_t i = 0; i < 2; ++i) {
                if (!Parallel(Unit(between), features[i]->direction)) {
                    ways.push_back(Unit(Cross(between, features[i]->direction)));
                }
            }
        }
        if (!Parallel(features[0]->direction, features[1]->direction)) {
            ways.push_back(Unit(Cross(features[0]->direction, features[1]->direction)));
        }
    }
    // The camera may point its up direction anywhere above the view, so take the part that lies in the view.
    const Vec3 inView = Sub(sight.up, Mul(sight.toward, Dot(sight.up, sight.toward)));
    const Vec3 sightUp = Length(inView) > 1.0e-6 ? Unit(inView) : sight.up;
    const Vec3 sightRight = Cross(sightUp, sight.toward);
    const auto upFor = [&](const Vec3& toward) {
        Vec3 best{};
        double most = -2.0;
        for (const auto& way : ways) {
            for (const double side : {1.0, -1.0}) {
                const double score = side * (Dot(way, sightUp) + 0.1 * Dot(way, sightRight)) - // Upright texts read along it, and so to the right
                                     (&way < ways.data() + 3 ? 0.0 : 0.05);
                if (Square(way, toward) && score > most) {
                    most = score;
                    best = Mul(way, side);
                }
            }
        }
        return most > -2.0 ? best : Unit(Cross(toward, std::abs(toward.x) < 0.9 ? Vec3{1.0, 0.0, 0.0} : Vec3{0.0, 1.0, 0.0}));
    };
    const auto nominal = Nominal(annotation, part);
    std::optional<drawing::Frame> best;
    double most = -10.0;
    for (const auto& way : ways) {
        for (const double side : {1.0, -1.0}) {
            const Vec3 toward = Mul(way, side);
            double score = Dot(toward, sight.toward);
            if (!features.empty() && !size) {
                // An arrow to a flat face is clear from the side of the face, one to a round face along its axis.
                const auto& first = *features[0];
                const bool good = first.HasAxis() ? Parallel(first.direction, way) : Square(first.direction, way);
                score += good ? 0.3 : 0.0;
            }
            if (size && std::any_of(features.begin(), features.end(), [&](const Feature* feature) { return feature->HasAxis() && Parallel(feature->direction, way); })) {
                score += 0.3; // A hole is seen round, and not from its side.
            }
            if (score <= most) {
                continue;
            }
            const Vec3 up = upFor(toward);
            const drawing::Frame frame{Cross(up, toward), up};
            if (size) {
                Annotation candidate = annotation;
                candidate.frame = frame;
                const auto shown = drawing::ShownValue(SizeToDraw(candidate, *size, part));
                const bool isTrue = shown && (size->kind == SizeKind::Angle || (nominal && std::abs(*shown - *nominal) < 1.0e-5 * (1.0 + *nominal)));
                if (!isTrue) {
                    score -= 5.0;
                    if (score <= most) {
                        continue;
                    }
                }
            }
            most = score;
            best = frame;
        }
    }
    return *best;
}

namespace {

kernel::Vec3 Flat(const Vec3& v, const Vec3& toward) {
    return Sub(v, Mul(toward, Dot(v, toward)));
}

kernel::Vec3 Direction(const Vec3& v, const drawing::Frame& frame) {
    return Length(v) > 1.0e-6 ? Unit(v) : Unit(Add(frame.right, frame.up));
}

void PlaceDistance(Size const* size, const Annotation& annotation, const Feature* first, bool isFlat, const PartFeatures& part,
                   const Vec3& toward, const Vec3& fromMiddle, const kernel::BoundingBox& box, const Sight& sight,
                   std::vector<Vec3>& ways, const drawing::Frame& frame) {
    if (size && size->kind == SizeKind::Distance && annotation.on.size() == 2 && first) {
        // Beside the part, square to the distance, and rather in front of it than behind it.
        const Vec3 along =
            isFlat ? first->direction
                   : Direction(Flat(Sub(part.Nearest(annotation.on[1], annotation.tip), annotation.tip), toward), frame);
        const Vec3 across = Unit(Cross(toward, along));
        const double side = Dot(fromMiddle, across) + 0.3 * Length(Sub(box.max, box.min)) * Dot(across, sight.toward);
        ways = {Mul(across, side < 0.0 ? -1.0 : 1.0)};
    } else if (isFlat && !Parallel(first->direction, toward)) {
        const Vec3 out = Unit(Flat(first->direction, toward));
        const Vec3 aside = Mul(Unit(Cross(toward, out)), Dot(Cross(toward, out), frame.right) < 0.0 ? -1.0 : 1.0);
        for (const double share : {0.5, -0.5, 0.0, 1.0, -1.0}) {
            ways.push_back(Unit(Add(out, Mul(aside, share))));
        }
    } else {
        // Away from the middle of the part, and rather to its front.
        const Vec3 out = Add(Direction(fromMiddle, frame), Mul(Flat(sight.toward, toward), 0.8));
        const Vec3 aside = Cross(toward, Direction(out, frame));
        for (const double share : {0.0, 0.6, -0.6, 1.5, -1.5}) {
            ways.push_back(Unit(Add(Direction(out, frame), Mul(aside, share))));
        }
    }
}

bool Clears(const Vec3& at, const Vec3& eye, const drawing::Frame& frame, double width, const std::array<Vec3, 8>& corners, double textHeight) {
    const Vec3 end = Add(at, Mul(frame.right, width));
    for (const Vec3& edge : {Vec3{1.0, 0.0, 0.0}, Vec3{0.0, 1.0, 0.0}, Vec3{0.0, 0.0, 1.0}, frame.right}) {
        const Vec3 normal = Cross(eye, edge);
        if (Length(normal) < 1.0e-6) {
            continue;
        }
        const Vec3 axis = Unit(normal);
        double low = std::numeric_limits<double>::max();
        double high = std::numeric_limits<double>::lowest();
        for (const auto& corner : corners) {
            low = std::min(low, Dot(corner, axis));
            high = std::max(high, Dot(corner, axis));
        }
        const auto [from, to] = std::minmax({Dot(at, axis), Dot(end, axis)});
        if (from > high + 2.5 * textHeight || to < low - 2.5 * textHeight) {
            return true;
        }
    }
    return false;
}

double Beside(const Vec3& way, double textHeight, double farthest, const Vec3& tip, const Vec3& toward, const Sight& sight,
              const drawing::Frame& frame, double width, const std::array<Vec3, 8>& corners) {
    double reach = 4.0 * textHeight;
    for (; reach < farthest; reach += textHeight) {
        const Vec3 at = Add(tip, Mul(way, reach));
        if (Clears(at, toward, frame, width, corners, textHeight) && Clears(at, sight.toward, frame, width, corners, textHeight)) {
            break;
        }
    }
    return reach;
}

void MoveAside(const Sight& sight, const std::vector<drawing::ModelAnnotation>& others, const drawing::Frame& frame, double width,
               Annotation& annotation, double textHeight, const std::vector<Vec3>& ways, const Vec3& tip, double farthest,
               const Vec3& toward, const std::array<Vec3, 8>& corners) {
    // Another way or further out while another text is there, as the viewer sees it.
    const Vec3 right = Unit(Cross(sight.up, sight.toward));
    const Vec3 up = Cross(sight.toward, right);
    const auto isFree = [&](const Vec3& at) {
        return std::none_of(others.begin(), others.end(), [&](const drawing::ModelAnnotation& other) {
            const Vec3 apart = Sub(other.at, Add(at, Mul(frame.right, 0.5 * width)));
            return other.id != annotation.id && std::abs(Dot(apart, right)) < 7.0 * textHeight + 0.5 * width * std::abs(Dot(frame.right, right)) && std::abs(Dot(apart, up)) < 3.0 * textHeight;
        });
    };
    annotation.offset = Mul(ways[0], Beside(ways[0], textHeight, farthest, tip, toward, sight, frame, width, corners));
    for (int further = 0; further < 6; ++further) {
        for (const auto& way : ways) {
            const Vec3 offset = Mul(way, Beside(way, textHeight, farthest, tip, toward, sight, frame, width, corners) + 2.5 * textHeight * further);
            if (isFree(Add(tip, offset))) {
                annotation.offset = offset;
                return;
            }
        }
    }
}

} // namespace

void Place(Annotation& annotation, const PartFeatures& part, const Sight& sight, double textHeight, const std::vector<drawing::ModelAnnotation>& others) {
    const Feature* first = annotation.on.empty() ? nullptr : part.Find(annotation.on[0]);
    const auto* size = std::get_if<Size>(&annotation.content);
    if (first) {
        annotation.tip = first->middle;
    }
    annotation.offset = {};
    annotation.frame = ChooseFrame(annotation, part, sight);
    const auto& frame = annotation.frame;
    const Vec3 toward = drawing::TowardViewer(frame);
    const bool isFlat = first && first->shape == Feature::Shape::Plane;
    if (first && first->shape != Feature::Shape::StraightEdge && (size || !isFlat || Dot(first->direction, sight.toward) < 0.25)) {
        // The middle is out of sight, so take the part of the outline that is nearest to the viewer.
        double most = std::numeric_limits<double>::lowest();
        const auto& outline = first->outline;
        for (std::size_t i = 0; i < outline.size(); ++i) {
            const Vec3 at = isFlat ? part.Nearest(annotation.on[0], Mul(Add(outline[i], outline[(i + 1) % outline.size()]), 0.5)) : outline[i];
            if (const double score = 10.0 * Dot(at, toward) + Dot(at, sight.toward); score > most) {
                most = score;
                annotation.tip = at;
            }
        }
    }
    if (const auto* sign = std::get_if<drawing::Sign>(&annotation.content); sign && annotation.on.size() == 2) {
        if (const auto* weld = std::get_if<drawing::Weld>(sign)) {
            if (const auto made = WeldOf(*weld, annotation.on, part); made.middle) {
                annotation.tip = *made.middle; // Also before the size is typed
            }
        }
    }
    const Vec3 tip = TipOf(annotation, part);
    const auto& box = part.Box();
    const Vec3 fromMiddle = Flat(Sub(tip, Mul(Add(box.min, box.max), 0.5)), toward);
    std::vector<Vec3> ways; // The best one first
    PlaceDistance(size, annotation, first, isFlat, part, toward, fromMiddle, box, sight, ways, frame);
    // Frames of tolerances and texts of round sizes begin at their left end, also when they are left of the part.
    double width = 0.0;
    if (const auto* sign = std::get_if<drawing::Sign>(&annotation.content); sign ? std::holds_alternative<drawing::GeometricTolerance>(*sign) : size && size->kind != SizeKind::Distance) {
        width = 0.9 * textHeight * static_cast<double>(Describe(annotation, part).size());
    }
    // How far out the text clears the box around the part, both in its own plane and as the viewer sees it.
    std::array<Vec3, 8> corners{};
    for (std::size_t i = 0; i < corners.size(); ++i) {
        corners[i] = {(i & 1) != 0 ? box.max.x : box.min.x, (i & 2) != 0 ? box.max.y : box.min.y, (i & 4) != 0 ? box.max.z : box.min.z};
    }
    const double farthest = 2.0 * Length(Sub(box.max, box.min)) + width;
    MoveAside(sight, others, frame, width, annotation, textHeight, ways, tip, farthest, toward, corners);
}

} // namespace spark3d::mbd
