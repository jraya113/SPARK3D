#include "shape_signatures.hpp"

#include "spark3d/package/json_numbers.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string>

namespace spark3d::document {

namespace {

using kernel::Vec3;
using nlohmann::json;

// In the order of kernel::FaceSurfaceType and kernel::EdgeCurveType
constexpr std::array kSurfaces{"plane", "cylinder", "cone", "sphere", "torus", "bspline", "bezier", "other"};
constexpr std::array kCurves{"line", "circle", "other"};

constexpr double kSizeShare = 0.01;    // How much of an area or a length two faces or edges may differ
constexpr double kDistance = 1.0e-3;   // In millimeters
constexpr double kLeastCosine = 0.99;

/// Nine digits are more than the comparison needs, and keep the file small.
double Short(double value) {
    std::array<char, 32> text{};
    std::snprintf(text.data(), text.size(), "%.9g", value);
    const double out = std::strtod(text.data(), nullptr);
    return out == 0.0 ? 0.0 : out; // Not -0
}

/// A coordinate, without the noise of a zero
json Place(const Vec3& v) {
    const auto coordinate = [](double value) { return Short(std::round(value * 1.0e6) / 1.0e6); };
    return {coordinate(v.x), coordinate(v.y), coordinate(v.z)};
}

bool IsFinite(const Vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

struct Signature {
    std::string kind;
    double size = 0.0;
    Vec3 middle{};
    Vec3 direction{};
};

/// The names of these values in the file
struct Keys {
    const char* kind;
    const char* size;
    const char* middle;
    const char* direction;
};
constexpr Keys kFaceKeys{"surf", "area", "centroid", "normal"};
constexpr Keys kEdgeKeys{"curve", "length", "midpoint", "direction"};

Signature Of(const kernel::FaceInfo& face) {
    return {kSurfaces.at(static_cast<std::size_t>(face.surfaceType)), face.area, face.centroid, face.normal};
}

/// The direction of an edge is that of its axis when it has one, otherwise from its start to its end.
Signature Of(const kernel::EdgeInfo& edge) {
    Vec3 along = edge.axis;
    if (edge.curveType != kernel::EdgeCurveType::Circle) {
        along = {edge.end.x - edge.start.x, edge.end.y - edge.start.y, edge.end.z - edge.start.z};
        const double length = std::sqrt(along.x * along.x + along.y * along.y + along.z * along.z);
        along = length > 1.0e-9 ? Vec3{along.x / length, along.y / length, along.z / length} : Vec3{};
    }
    return {kCurves.at(static_cast<std::size_t>(edge.curveType)), edge.length, edge.midpoint, along};
}

json ToJson(const Signature& s, const Keys& keys) {
    if (!std::isfinite(s.size) || !IsFinite(s.middle) || !IsFinite(s.direction)) {
        return nullptr;
    }
    return {{keys.kind, s.kind}, {keys.size, Short(s.size)}, {keys.middle, Place(s.middle)}, {keys.direction, Place(s.direction)}};
}

Vec3 VecFrom(const json& j) {
    return {j.at(0).get<double>(), j.at(1).get<double>(), j.at(2).get<double>()};
}

Signature FromJson(const json& j, const Keys& keys) {
    return {j.at(keys.kind).get<std::string>(), j.at(keys.size).get<double>(), VecFrom(j.at(keys.middle)), VecFrom(j.at(keys.direction))};
}

/// An edge can run the other way after it was read, so its direction counts without its sign.
bool Fits(const Signature& a, const Signature& b, bool isEdge) {
    const auto isNone = [](const Vec3& v) { return v.x == 0.0 && v.y == 0.0 && v.z == 0.0; };
    const double cosine = a.direction.x * b.direction.x + a.direction.y * b.direction.y + a.direction.z * b.direction.z;
    const bool sameWay = isNone(a.direction) || isNone(b.direction) || (isEdge ? std::abs(cosine) : cosine) >= kLeastCosine;
    const double apart = std::hypot(a.middle.x - b.middle.x, a.middle.y - b.middle.y, a.middle.z - b.middle.z);
    return a.kind == b.kind && sameWay && apart <= kDistance &&
           std::abs(a.size - b.size) <= kSizeShare * std::max(std::abs(a.size), std::abs(b.size)) + 1.0e-9;
}

template <typename Ref>
std::vector<std::size_t> Match(const json& items, const std::vector<Ref>& refs, const Keys& keys, bool isEdge) {
    constexpr auto kNone = static_cast<std::size_t>(-1);
    std::vector<std::size_t> places(items.size(), kNone);
    if (items.size() != refs.size()) {
        return {};
    }
    std::vector<Signature> now;
    now.reserve(refs.size());
    for (const auto& ref : refs) {
        now.push_back(Of(ref.info));
    }
    std::vector<bool> taken(refs.size(), false);
    std::vector<std::optional<Signature>> wanted(items.size());
    for (std::size_t i = 0; i < items.size(); ++i) {
        const int index = package::WholeNumber(items[i].at("mapIndex"));
        const auto sig = items[i].find("sig");
        if (sig != items[i].end() && !sig->is_null()) {
            wanted[i] = FromJson(*sig, keys);
        }
        const auto place = static_cast<std::size_t>(index);
        if (index < 0 || place >= refs.size() || taken[place]) {
            continue;
        }
        if (!wanted[i] || Fits(*wanted[i], now[place], isEdge)) {
            places[i] = place;
            taken[place] = true;
        }
    }
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (places[i] != kNone) {
            continue;
        }
        for (std::size_t place = 0; wanted[i] && place < refs.size(); ++place) {
            if (!taken[place] && Fits(*wanted[i], now[place], isEdge)) {
                if (places[i] != kNone) {
                    return {}; // It could be either.
                }
                places[i] = place;
            }
        }
        if (places[i] == kNone) {
            return {};
        }
        taken[places[i]] = true;
    }
    return places;
}

} // namespace

json SignatureOf(const kernel::FaceInfo& face) {
    return ToJson(Of(face), kFaceKeys);
}

json SignatureOf(const kernel::EdgeInfo& edge) {
    return ToJson(Of(edge), kEdgeKeys);
}

std::vector<std::size_t> MatchSignatures(const json& items, const std::vector<FaceRef>& faces) {
    return Match(items, faces, kFaceKeys, false);
}

std::vector<std::size_t> MatchSignatures(const json& items, const std::vector<EdgeRef>& edges) {
    return Match(items, edges, kEdgeKeys, true);
}

} // namespace spark3d::document
