#include "spark3d/document/decals.hpp"

#include "spark3d/document/command_session.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <optional>

namespace spark3d::document {

namespace {

using kernel::DecalPlace;
using kernel::Vec3;

constexpr double kTiny = 1.0e-9;

double Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 Cross(const Vec3& a, const Vec3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
Vec3 Sum(const Vec3& a, const Vec3& b, double times = 1.0) { return {a.x + times * b.x, a.y + times * b.y, a.z + times * b.z}; }
double Length(const Vec3& a) { return std::sqrt(Dot(a, a)); }
Vec3 Unit(const Vec3& a) {
    const double length = Length(a);
    return length > kTiny ? Vec3{a.x / length, a.y / length, a.z / length} : Vec3{};
}
/// Turned around an axis of length 1 through the origin.
Vec3 Turned(const Vec3& v, const Vec3& axis, double angle) {
    const double c = std::cos(angle);
    const Vec3 side = Cross(axis, v);
    return Sum(Sum({c * v.x, c * v.y, c * v.z}, side, std::sin(angle)), axis, (1.0 - c) * Dot(axis, v));
}

double Value(const FeatureNode& f, const char* name, double otherwise) {
    const auto found = f.parameters.find(name);
    return found == f.parameters.end() ? otherwise : found->second;
}

/// True for the face itself and for the pieces that it was divided into.
bool IsPartOf(const FaceRef& face, const std::string& id) {
    return face.id == id || face.parentId == id || face.id.starts_with(id + ".");
}

/// Upright pictures stand upright, and lying ones have their upper edge to the back.
void SetUpright(DecalPlace& place) {
    const Vec3& n = place.normal;
    const Vec3 top = std::abs(n.z) < 0.999 ? Vec3{0.0, 0.0, 1.0} : Vec3{0.0, 1.0, 0.0};
    place.up = Unit(Sum(top, n, -Dot(top, n)));
    place.right = Cross(place.up, n);
}

/// The middle of a face counts by its outline, so that holes in it do not move the picture.
std::optional<DecalPlace> MiddleOf(const kernel::Shape& body, const std::vector<const FaceRef*>& pieces) {
    DecalPlace place;
    kernel::BoundingBox box = pieces.front()->info.bounds;
    Vec3 weighed{};
    double area = 0.0;
    for (const auto* piece : pieces) {
        const auto& b = piece->info.bounds;
        box.min = {std::min(box.min.x, b.min.x), std::min(box.min.y, b.min.y), std::min(box.min.z, b.min.z)};
        box.max = {std::max(box.max.x, b.max.x), std::max(box.max.y, b.max.y), std::max(box.max.z, b.max.z)};
        weighed = Sum(weighed, piece->info.centroid, piece->info.area);
        area += piece->info.area;
    }
    if (area <= 0.0) {
        return std::nullopt;
    }
    weighed = {weighed.x / area, weighed.y / area, weighed.z / area};
    const auto& first = pieces.front()->info;
    if (first.surfaceType == kernel::FaceSurfaceType::Cylinder) {
        const auto wall = kernel::DescribeCylinderFace(body, first.index);
        if (!wall || wall.value.radius <= 0.0) {
            return std::nullopt;
        }
        place.radius = wall.value.radius;
        place.axis = Unit(wall.value.axis.direction);
        place.isHole = kernel::IsHoleWall(body, first.index);
        double low = 0.0;
        double high = wall.value.length;
        for (const auto* piece : pieces) {
            if (const auto other = kernel::DescribeCylinderFace(body, piece->info.index)) {
                const double start = Dot(Sum(other.value.axis.origin, wall.value.axis.origin, -1.0), place.axis);
                const double end = start + other.value.length * Dot(other.value.axis.direction, place.axis);
                low = std::min({low, start, end});
                high = std::max({high, start, end});
            }
        }
        place.middle = Sum(wall.value.axis.origin, place.axis, 0.5 * (low + high));
        const Vec3 from = Sum(weighed, place.middle, -1.0);
        Vec3 out = Sum(from, place.axis, -Dot(from, place.axis));
        if (Length(out) < 0.25 * place.radius) { // All around, perhaps with holes in it: the front
            const Vec3 front = std::abs(place.axis.y) < 0.9 ? Vec3{0.0, -1.0, 0.0} : Vec3{0.0, 0.0, 1.0};
            out = Sum(front, place.axis, -Dot(front, place.axis));
        }
        out = Unit(out);
        place.normal = place.isHole ? Vec3{-out.x, -out.y, -out.z} : out;
    } else {
        place.normal = Unit(first.normal);
        if (Length(place.normal) < 0.5) {
            return std::nullopt;
        }
        const Vec3 middle{0.5 * (box.min.x + box.max.x), 0.5 * (box.min.y + box.max.y), 0.5 * (box.min.z + box.max.z)};
        place.middle = Sum(middle, place.normal, Dot(Sum(first.centroid, middle, -1.0), place.normal));
    }
    SetUpright(place);
    return place;
}

/// Moves the picture over the surface, and turns it there.
void Shift(DecalPlace& place, double toRight, double up, double turn) {
    const Vec3 way = Sum({toRight * place.right.x, toRight * place.right.y, toRight * place.right.z}, place.up, up);
    if (place.radius > 0.0) {
        const Vec3 away = place.isHole ? Vec3{-place.normal.x, -place.normal.y, -place.normal.z} : place.normal;
        const double angle = Dot(way, Cross(place.axis, away)) / place.radius;
        for (Vec3* direction : {&place.normal, &place.right, &place.up}) {
            *direction = Turned(*direction, place.axis, angle);
        }
        place.middle = Sum(place.middle, place.axis, Dot(way, place.axis));
    } else {
        place.middle = Sum(place.middle, way);
    }
    for (Vec3* direction : {&place.right, &place.up}) {
        *direction = Turned(*direction, place.normal, turn);
    }
}

/// How a body lies compared with an equal one, which may be its mirror image.
class Placement {
public:
    static std::optional<Placement> Between(const kernel::Shape& from, const kernel::Shape& to, bool mirrored) {
        const auto a = PointsOf(from);
        const auto b = PointsOf(to);
        if (a.size() != b.size() || a.empty()) {
            return std::nullopt;
        }
        // Three points far apart from each other
        std::size_t second = 0;
        for (std::size_t i = 0; i < a.size(); ++i) {
            second = Length(Sum(a[i], a[0], -1.0)) > Length(Sum(a[second], a[0], -1.0)) ? i : second;
        }
        const Vec3 along = Unit(Sum(a[second], a[0], -1.0));
        const auto aside = [&](std::size_t i) { return Length(Cross(along, Sum(a[i], a[0], -1.0))); };
        std::size_t third = 0;
        for (std::size_t i = 0; i < a.size(); ++i) {
            third = aside(i) > aside(third) ? i : third;
        }
        if (aside(third) < 1.0e-4) {
            return std::nullopt;
        }
        Placement out;
        out.from_ = FrameOf(a[0], a[second], a[third], false);
        out.to_ = FrameOf(b[0], b[second], b[third], mirrored);
        return out;
    }

    [[nodiscard]] Vec3 Direction(const Vec3& v) const {
        Vec3 out{};
        for (std::size_t i = 0; i < 3; ++i) {
            out = Sum(out, to_.axes[i], Dot(v, from_.axes[i]));
        }
        return out;
    }
    [[nodiscard]] Vec3 Point(const Vec3& p) const { return Sum(to_.origin, Direction(Sum(p, from_.origin, -1.0))); }

private:
    struct Frame {
        Vec3 origin{};
        std::array<Vec3, 3> axes{};
    };
    static Frame FrameOf(const Vec3& a, const Vec3& b, const Vec3& c, bool mirrored) {
        const Vec3 x = Unit(Sum(b, a, -1.0));
        const Vec3 z = Unit(Cross(x, Sum(c, a, -1.0)));
        return {a, {x, Cross(z, x), mirrored ? Vec3{-z.x, -z.y, -z.z} : z}};
    }
    static std::vector<Vec3> PointsOf(const kernel::Shape& shape) {
        std::vector<Vec3> points;
        for (const auto& face : kernel::KernelAdapter::EnumerateFaces(shape)) {
            points.push_back(face.centroid);
        }
        for (const auto& edge : kernel::KernelAdapter::EnumerateEdges(shape)) {
            points.push_back(edge.midpoint);
        }
        return points;
    }

    Frame from_{};
    Frame to_{};
};

DecalPlace Moved(DecalPlace place, const Placement& by, bool mirrored) {
    place.middle = by.Point(place.middle);
    for (Vec3* direction : {&place.normal, &place.right, &place.up, &place.axis}) {
        *direction = by.Direction(*direction);
    }
    place.flipped = place.flipped != mirrored; // Text stays readable on a mirrored part.
    return place;
}

} // namespace

Decal DecalOf(const ICommandSession& session, const FeatureNode& f) {
    Decal out;
    out.featureId = f.id;
    out.bodyId = f.targetBodyId;
    const auto body = session.GetBodyShape(f.targetBodyId);
    const double width = Value(f, param::kWidth, 0.0);
    if (!body || !f.picture || f.targetFaceIds.empty() || width <= 0.0) {
        return out;
    }
    const auto faces = session.ListFaces(f.targetBodyId);
    std::vector<const FaceRef*> first;
    for (const auto& id : f.targetFaceIds) {
        for (const auto& face : faces) {
            if (!IsPartOf(face, id)) {
                continue;
            }
            if (id == f.targetFaceIds.front()) {
                first.push_back(&face);
            }
            if (std::find(out.faces.begin(), out.faces.end(), face.currentIndex) == out.faces.end()) {
                out.faces.push_back(face.currentIndex);
            }
        }
    }
    auto place = first.empty() ? std::nullopt : MiddleOf(body.value, first);
    if (!place) {
        out.faces.clear();
        return out;
    }
    Shift(*place, Value(f, param::kOffsetU, 0.0), Value(f, param::kOffsetV, 0.0), Value(f, param::kTurnDeg, 0.0) * std::numbers::pi / 180.0);
    place->flipped = Value(f, param::kFlipped, 0.0) != 0.0;
    place->width = width;
    place->height = width * f.picture->aspect;
    out.place = *place;
    out.picture = f.picture;
    out.opacity = 0.01 * std::clamp(Value(f, param::kOpacity, 100.0), 0.0, 100.0);
    return out;
}

std::vector<Decal> DecalsOf(const ICommandSession& session) {
    std::vector<Decal> all;
    const auto features = session.ListFeatures();
    const bool hasParts = std::any_of(features.begin(), features.end(), [](const FeatureNode& f) { return f.component && !f.component->decals.empty(); });
    for (const auto& body : hasParts ? session.ListBodies() : std::vector<BodySummary>{}) {
        const auto placed = ComponentOfBody(features, body.id);
        if (!placed.component || !placed.component->component || placed.component->component->decals.empty()) {
            continue;
        }
        const auto& part = *placed.component->component;
        const auto shape = session.GetBodyShape(body.id);
        // It has its faces in the same order, unless the assembly has changed it.
        const auto by = shape ? Placement::Between(part.shape, shape.value, placed.mirrored) : std::nullopt;
        for (auto decal : by ? part.decals : std::vector<Decal>{}) {
            decal.bodyId = body.id;
            decal.featureId.clear();
            decal.place = Moved(decal.place, *by, placed.mirrored);
            all.push_back(std::move(decal));
        }
    }
    for (const auto& f : features) {
        if (f.type == FeatureType::Decal && IsActive(f)) {
            if (auto decal = DecalOf(session, f); !decal.faces.empty()) {
                all.push_back(std::move(decal));
            }
        }
    }
    return all;
}

} // namespace spark3d::document
