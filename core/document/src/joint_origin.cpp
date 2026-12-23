#include "joint_origin.hpp"

#include "spark3d/assembly/datum.hpp"
#include "spark3d/document/feature_params.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <numbers>
#include <string_view>

namespace spark3d::document {

namespace {

using kernel::Plane3;
using kernel::Vec3;

bool IsEdge(std::string_view itemId) { return itemId.find("/edge/") != std::string_view::npos; }

Vec3 Plus(const Vec3& a, const Vec3& b, double scale = 1.0) { return {a.x + scale * b.x, a.y + scale * b.y, a.z + scale * b.z}; }
double Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 Cross(const Vec3& a, const Vec3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
Vec3 Times(const Vec3& v, double scale) { return {v.x * scale, v.y * scale, v.z * scale}; }
double Length(const Vec3& v) { return std::sqrt(Dot(v, v)); }

/// `x` made square to `z`, or any direction square to it.
Vec3 SquareTo(const Vec3& z, const Vec3& x) {
    Vec3 out = Plus(x, z, -Dot(x, z));
    if (Length(out) < 1.0e-6) {
        out = Cross(z, std::abs(z.x) < 0.6 ? Vec3{1.0, 0.0, 0.0} : Vec3{0.0, 1.0, 0.0});
    }
    return Times(out, 1.0 / Length(out));
}

} // namespace

kernel::Result<ShapeItem> FindItem(const ComponentPart& part, const std::string& bodyId, const std::string& itemId) {
    using Out = kernel::Result<ShapeItem>;
    if (part.shape.IsNull()) {
        return Out::Failure(part.error.empty() ? "The part '" + part.name + "' is empty" : part.error);
    }
    const bool edge = IsEdge(itemId);
    const std::string prefix = bodyId + (edge ? "/edge/" : "/face/");
    const std::string own = itemId.starts_with(prefix) ? itemId.substr(prefix.size()) : std::string();
    const auto& ids = edge ? part.edgeIds : part.faceIds;
    int index = -1;
    if (ids.empty()) {
        const auto [end, failed] = std::from_chars(own.data(), own.data() + own.size(), index);
        if (failed != std::errc{} || end != own.data() + own.size()) {
            index = -1;
        }
    } else if (const auto found = std::find(ids.begin(), ids.end(), own); found != ids.end()) {
        index = static_cast<int>(found - ids.begin());
    }
    if (index < 0) {
        return Out::Failure(std::string(edge ? "The edge" : "The face") + " is not in the part '" + part.name + "' any more");
    }
    return Out::Success({&part.shape, edge, index});
}

kernel::Result<ShapeItem> FindItem(const BodyView& body, const std::string& itemId) {
    const auto find = [&](const auto& refs) {
        const auto found = std::find_if(refs.begin(), refs.end(), [&](const auto& ref) { return ref.id == itemId; });
        return found == refs.end() ? -1 : found->currentIndex;
    };
    return kernel::Result<ShapeItem>::Success(IsEdge(itemId) ? ShapeItem{body.shape, true, find(*body.edges)}
                                                             : ShapeItem{body.shape, false, find(*body.faces)});
}

kernel::Result<assembly::Datum> DatumOf(const kernel::Result<ShapeItem>& item) {
    if (!item) {
        return kernel::Result<assembly::Datum>::Failure(item.error);
    }
    return item.value.isEdge ? assembly::DatumOfEdge(*item.value.shape, item.value.index)
                             : assembly::DatumOfFace(*item.value.shape, item.value.index);
}

kernel::Result<Plane3> FrameOf(const FeatureNode& origin,
                               const std::function<kernel::Result<ShapeItem>(const std::string&)>& find) {
    using Out = kernel::Result<Plane3>;
    const auto first = DatumOf(find(origin.targetFaceId));
    if (!first) {
        return Out::Failure(first.error);
    }
    Plane3 at{first.value.point, first.value.direction, first.value.xDir};
    if (!origin.toolFaceId.empty()) {
        const auto second = DatumOf(find(origin.toolFaceId));
        if (!second) {
            return Out::Failure(second.error);
        }
        at.origin = Times(Plus(first.value.point, second.value.point), 0.5);
        // Two faces that look away from each other give the direction of the first one.
        if (const Vec3 between = Plus(first.value.direction, second.value.direction, -1.0); Length(between) > 1.0e-6) {
            at.normal = Times(between, 1.0 / Length(between));
        }
    }
    const auto value = [&](const char* name) {
        const auto found = origin.parameters.find(name);
        return found == origin.parameters.end() ? 0.0 : found->second;
    };
    if (value(param::kFlipped) != 0.0) {
        at.normal = Times(at.normal, -1.0);
    }
    at.xDir = SquareTo(at.normal, at.xDir);
    const Vec3 y = Cross(at.normal, at.xDir);
    const double turn = value(param::kAngleDeg) * std::numbers::pi / 180.0;
    at.xDir = SquareTo(at.normal, Plus(Times(at.xDir, std::cos(turn)), y, std::sin(turn)));
    // Along the turned axes, as they are drawn
    at.origin = FromPlace(at, {{value(param::kDx), value(param::kDy), value(param::kDz)}, {0, 0, 1}, {1, 0, 0}}).origin;
    return Out::Success(at);
}

assembly::Datum DatumAt(const Plane3& frame) {
    return {assembly::Datum::Form::Circle, frame.origin, frame.normal, frame.xDir, 0.0};
}

Plane3 InPlace(const Plane3& place, const Plane3& frame) {
    const Vec3 y = Cross(place.normal, place.xDir);
    const auto turned = [&](const Vec3& v) { return Vec3{Dot(v, place.xDir), Dot(v, y), Dot(v, place.normal)}; };
    return {turned(Plus(frame.origin, place.origin, -1.0)), turned(frame.normal), turned(frame.xDir)};
}

Plane3 FromPlace(const Plane3& place, const Plane3& frame) {
    const Vec3 y = Cross(place.normal, place.xDir);
    const auto turned = [&](const Vec3& v) { return Plus(Plus(Times(place.xDir, v.x), y, v.y), place.normal, v.z); };
    return {Plus(place.origin, turned(frame.origin)), turned(frame.normal), turned(frame.xDir)};
}

} // namespace spark3d::document
