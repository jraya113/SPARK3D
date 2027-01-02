#include "size_places.hpp"

#include "math.hpp"

#include <algorithm>
#include <cmath>

namespace spark3d::mbd {

using namespace math;

namespace {

/// The place of a face or edge for a size. Nothing for surfaces without one.
std::optional<drawing::ModelPlace> PlaceOf(const Feature& feature) {
    using Kind = drawing::ModelPlace::Kind;
    using Shape = Feature::Shape;
    drawing::ModelPlace out{Kind::Line, feature.point, feature.direction, feature.radius, feature.outline};
    switch (feature.shape) {
    case Shape::Plane:
        out.kind = Kind::Plane;
        return out;
    case Shape::Cylinder:
    case Shape::Cone:
    case Shape::StraightEdge:
    case Shape::RoundEdge:
        return out;
    case Shape::Sphere:
    case Shape::Torus:
        out.kind = Kind::Point;
        return out;
    case Shape::Other:
        break;
    }
    return std::nullopt;
}

} // namespace

std::vector<drawing::ModelPlace> PlacesOf(const Annotation& annotation, SizeKind kind, const PartFeatures& part) {
    std::vector<drawing::ModelPlace> out;
    for (const auto& reference : annotation.on) {
        const Feature* feature = part.Find(reference);
        const auto place = feature ? PlaceOf(*feature) : std::nullopt;
        if (!place) {
            return {};
        }
        out.push_back(*place);
    }
    const bool isRound = kind == SizeKind::Diameter || kind == SizeKind::Radius;
    if (kind == SizeKind::Distance && out.size() == 1) { // The length of an edge
        if (part.Find(annotation.on[0])->shape != Feature::Shape::StraightEdge || out[0].outline.empty()) {
            return {};
        }
        const auto ends = out[0].outline;
        out = {{drawing::ModelPlace::Kind::Point, ends.front(), {}, 0.0, {}}, {drawing::ModelPlace::Kind::Point, ends.back(), {}, 0.0, {}}};
    }
    return out.size() == (isRound ? 1U : 2U) ? out : std::vector<drawing::ModelPlace>{};
}

std::optional<double> DistanceBetween(const drawing::ModelPlace& a, const drawing::ModelPlace& b) {
    using Kind = drawing::ModelPlace::Kind;
    if (b.kind == Kind::Plane && a.kind != Kind::Plane) {
        return DistanceBetween(b, a);
    }
    if (a.kind == Kind::Plane) {
        const bool fits = b.kind == Kind::Point || (b.kind == Kind::Plane ? Parallel(a.direction, b.direction) : Square(a.direction, b.direction));
        return fits ? std::optional(std::abs(Dot(Sub(b.point, a.point), a.direction))) : std::nullopt;
    }
    if (a.kind == Kind::Line && b.kind == Kind::Line) {
        return Parallel(a.direction, b.direction) ? std::optional(FromAxis(b.point, a.point, a.direction)) : std::nullopt;
    }
    if (a.kind == Kind::Line || b.kind == Kind::Line) {
        const auto& line = a.kind == Kind::Line ? a : b;
        return FromAxis(a.kind == Kind::Line ? b.point : a.point, line.point, line.direction);
    }
    return Length(Sub(b.point, a.point));
}

std::optional<double> AngleBetween(const drawing::ModelPlace& a, const drawing::ModelPlace& b) {
    using Kind = drawing::ModelPlace::Kind;
    if (a.kind == Kind::Point || b.kind == Kind::Point || Parallel(a.direction, b.direction)) {
        // A plane and an axis with parallel directions are square to each other, which is no angle to write.
        return std::nullopt;
    }
    if (a.kind != b.kind && Square(a.direction, b.direction)) {
        return std::nullopt;
    }
    return std::acos(std::clamp(std::abs(Dot(a.direction, b.direction)), 0.0, 1.0)) * 180.0 / kPi;
}

std::vector<SizeKind> PossibleSizes(const std::vector<Reference>& on, const PartFeatures& part) {
    using Shape = Feature::Shape;
    if (on.empty() || on.size() > 2) {
        return {};
    }
    std::vector<const Feature*> features;
    for (const auto& reference : on) {
        features.push_back(part.Find(reference));
        if (!features.back()) {
            return {};
        }
    }
    if (on.size() == 1) {
        const auto& feature = *features[0];
        switch (feature.shape) {
        case Shape::Cylinder:
        case Shape::RoundEdge:
            // Half a circle or more has a diameter.
            return feature.sweep > kPi - 1.0e-6 ? std::vector{SizeKind::Diameter, SizeKind::Radius} : std::vector{SizeKind::Radius, SizeKind::Diameter};
        case Shape::Sphere:
            return {SizeKind::Diameter, SizeKind::Radius};
        case Shape::StraightEdge:
            return {SizeKind::Distance};
        default:
            return {};
        }
    }
    const auto a = PlaceOf(*features[0]);
    const auto b = PlaceOf(*features[1]);
    if (!a || !b) {
        return {};
    }
    std::vector<SizeKind> out;
    if (DistanceBetween(*a, *b).value_or(0.0) > 1.0e-6) {
        out.push_back(SizeKind::Distance);
    }
    if (AngleBetween(*a, *b)) {
        out.push_back(SizeKind::Angle);
    }
    return out;
}

} // namespace spark3d::mbd
