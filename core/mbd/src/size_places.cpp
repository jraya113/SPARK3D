#include "size_places.hpp"

#include "math.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace spark3d::mbd {

using namespace math;

namespace {

/// An edge with every point at the same distance from a plane, such as the rim of a hole in a parallel face.
bool IsLevel(const Reference& edge, const Feature& feature, const drawing::ModelPlace& plane) {
    if (!edge.edge || feature.outline.empty()) {
        return false;
    }
    const double level = Dot(feature.outline.front(), plane.direction);
    return std::all_of(feature.outline.begin(), feature.outline.end(), [&](const Vec3& p) { return std::abs(Dot(p, plane.direction) - level) < 1.0e-4; });
}

/// The two sides of a cone in the plane of the annotation. Empty when its axis does not lie in that plane.
std::vector<drawing::ModelPlace> SidesOf(const Feature& cone, const drawing::Frame& frame) {
    const Vec3 toward = drawing::TowardViewer(frame);
    if (!Square(toward, cone.direction) || cone.outline.empty()) {
        return {};
    }
    double low = std::numeric_limits<double>::max();
    double high = 0.0;
    double side = 1.0; // The cone opens along its axis or against it.
    for (const auto& p : cone.outline) {
        const double reach = Dot(Sub(p, cone.tip), cone.direction);
        low = std::min(low, std::abs(reach) / std::cos(cone.halfAngle));
        high = std::max(high, std::abs(reach) / std::cos(cone.halfAngle));
        side = std::abs(reach) > 1.0e-9 && reach < 0.0 ? -1.0 : side;
    }
    const Vec3 along = Mul(cone.direction, side * std::cos(cone.halfAngle));
    const Vec3 across = Mul(Cross(toward, cone.direction), std::sin(cone.halfAngle));
    std::vector<drawing::ModelPlace> out;
    for (const double turn : {1.0, -1.0}) {
        const Vec3 way = Add(along, Mul(across, turn));
        out.push_back({drawing::ModelPlace::Kind::Line, cone.tip, way, 0.0, {Add(cone.tip, Mul(way, low)), Add(cone.tip, Mul(way, high))}});
    }
    return out;
}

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

/// From a plane to an edge that lies parallel to it, which has no direction of its own there. Otherwise empty.
std::vector<drawing::ModelPlace> LevelPlaces(const std::vector<Reference>& on, const std::vector<const Feature*>& features) {
    for (std::size_t i = 0; on.size() == 2 && i < 2; ++i) {
        const auto& edge = *features[1 - i];
        const auto plane = features[i]->shape == Feature::Shape::Plane && !on[i].edge ? PlaceOf(*features[i]) : std::nullopt;
        const bool isOpen = edge.shape == Feature::Shape::Other || (plane && edge.shape == Feature::Shape::RoundEdge && Parallel(edge.direction, plane->direction));
        if (plane && isOpen && IsLevel(on[1 - i], edge, *plane)) {
            std::vector<drawing::ModelPlace> out{*plane, {drawing::ModelPlace::Kind::Point, edge.middle, {}, 0.0, {}}};
            if (i == 1) {
                std::swap(out[0], out[1]);
            }
            return out;
        }
    }
    return {};
}

} // namespace

std::vector<drawing::ModelPlace> PlacesOf(const Annotation& annotation, SizeKind kind, const PartFeatures& part) {
    std::vector<drawing::ModelPlace> out;
    std::vector<const Feature*> features;
    for (const auto& reference : annotation.on) {
        features.push_back(part.Find(reference));
        if (!features.back()) {
            return {};
        }
    }
    if (kind == SizeKind::Angle && features.size() == 1 && features[0]->shape == Feature::Shape::Cone) {
        return SidesOf(*features[0], annotation.frame);
    }
    const auto level = kind == SizeKind::Distance ? LevelPlaces(annotation.on, features) : std::vector<drawing::ModelPlace>{};
    if (!level.empty()) {
        return level;
    }
    for (const auto* feature : features) {
        const auto place = PlaceOf(*feature);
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
        case Shape::Cone:
            return {SizeKind::Angle};
        default:
            return {};
        }
    }
    if (const auto level = LevelPlaces(on, features); !level.empty()) {
        return DistanceBetween(level[0], level[1]).value_or(0.0) > 1.0e-6 ? std::vector{SizeKind::Distance} : std::vector<SizeKind>{};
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
