#include "spark3d/document/datums.hpp"

#include "feature_support.hpp"
#include "spark3d/document/feature_params.hpp"

#include <algorithm>
#include <array>
#include <map>
#include <sstream>
#include <utility>

namespace spark3d::document {

using namespace support;

namespace {

constexpr std::array<std::string_view, 3> kPlanes{"origin/yz", "origin/xz", "origin/xy"};
constexpr std::array<std::pair<std::string_view, std::string_view>, 3> kPlaneNames{
    std::pair{kPlanes[0], "YZ Plane"}, std::pair{kPlanes[1], "XZ Plane"}, std::pair{kPlanes[2], "XY Plane"}};
constexpr std::array<std::pair<std::string_view, std::string_view>, 3> kAxes{
    std::pair{"origin/x", "X Axis"}, std::pair{"origin/y", "Y Axis"}, std::pair{"origin/z", "Z Axis"}};

using Choices = std::map<std::string, bool, std::less<>>;

/// One line for each thing that someone has shown or hidden: "+" or "-" and its ID.
Choices ReadChoices(const ICommandSession& session) {
    Choices choices;
    std::istringstream lines(session.Record(kDatumsRecord));
    for (std::string line; std::getline(lines, line);) {
        if (line.size() > 1 && (line[0] == '+' || line[0] == '-')) {
            choices[line.substr(1)] = line[0] == '+';
        }
    }
    return choices;
}

bool IsShown(const Choices& choices, std::string_view id) {
    const auto choice = choices.find(id);
    return choice == choices.end() ? OriginPlaneOf(id) < 0 : choice->second;
}

/// Where a work axis or a work point lies.
kernel::Result<Plane3> PlaceOf(const ICommandSession& session, const FeatureNode& f) {
    FeatureContext context;
    kernel::Shape shape;
    std::vector<FaceRef> faces;
    if (!f.targetFaceId.empty()) {
        if (const auto body = session.GetBodyShape(f.targetBodyId)) {
            shape = body.value;
            faces = session.ListFaces(f.targetBodyId);
        }
    }
    context.findBody = [&](std::string_view) { return shape.IsNull() ? BodyView{} : BodyView{&shape, &faces}; };
    return f.type == FeatureType::WorkAxis ? WorkAxisOf(f, context) : WorkPointOf(f, context);
}

} // namespace

bool operator==(const Datum& a, const Datum& b) {
    const auto same = [](const kernel::Vec3& p, const kernel::Vec3& q) { return p.x == q.x && p.y == q.y && p.z == q.z; };
    return a.id == b.id && a.name == b.name && a.kind == b.kind && a.shown == b.shown &&
           same(a.place.origin, b.place.origin) && same(a.place.normal, b.place.normal) && same(a.place.xDir, b.place.xDir);
}

std::vector<Datum> ListDatums(const ICommandSession& session) {
    const auto choices = ReadChoices(session);
    std::vector<Datum> out;
    for (int i = 0; i < 3; ++i) {
        const auto& [id, name] = kPlaneNames[static_cast<std::size_t>(i)];
        out.push_back({std::string(id), std::string(name), DatumKind::Plane, OriginPlane(i), IsShown(choices, id)});
    }
    for (int i = 0; i < 3; ++i) {
        const auto& [id, name] = kAxes[static_cast<std::size_t>(i)];
        const Vec3 along = AxisDirection(i);
        out.push_back({std::string(id), std::string(name), DatumKind::Axis, {{}, along, AnyPerpendicular(along)}, IsShown(choices, id)});
    }
    out.push_back({"origin/center", "Center Point", DatumKind::Point, {}, IsShown(choices, "origin/center")});
    for (const auto& feature : session.ListFeatures()) {
        if (!IsWorkFeature(feature.type) || !IsActive(feature)) {
            continue;
        }
        const DatumKind kind = feature.type == FeatureType::WorkPlane  ? DatumKind::Plane
                               : feature.type == FeatureType::WorkAxis ? DatumKind::Axis
                                                                       : DatumKind::Point;
        const bool shown = IsShown(choices, feature.id);
        if (GetInt(feature, param::kKind, 0) != 0) { // It stays where it was made.
            out.push_back({feature.id, feature.name, kind, feature.plane, shown});
            continue;
        }
        if (kind != DatumKind::Plane) {
            if (const auto place = PlaceOf(session, feature)) {
                out.push_back({feature.id, feature.name, kind, place.value, shown});
            }
            continue;
        }
        FeatureNode probe;
        probe.type = FeatureType::Sketch;
        probe.referenceFeatureId = feature.id;
        if (const auto plane = session.PlaneForSketch(probe)) {
            out.push_back({feature.id, feature.name, kind, plane.value, shown});
        }
    }
    return out;
}

bool IsWorkFeature(FeatureType type) {
    return type == FeatureType::WorkPlane || type == FeatureType::WorkAxis || type == FeatureType::WorkPoint;
}

bool IsDatumShown(const ICommandSession& session, std::string_view id) {
    return IsShown(ReadChoices(session), id);
}

CommandResult ShowDatums(ICommandSession& session, const std::vector<std::string>& ids, bool shown) {
    auto choices = ReadChoices(session);
    for (const auto& id : ids) {
        choices.insert_or_assign(id, shown);
    }
    std::string text;
    for (const auto& [each, on] : choices) {
        if (on != IsShown({}, each)) {
            text += (on ? '+' : '-') + each + '\n';
        }
    }
    return session.SetRecord(kDatumsRecord, std::move(text));
}

int OriginPlaneOf(std::string_view datumId) {
    const auto found = std::find(kPlanes.begin(), kPlanes.end(), datumId);
    return found == kPlanes.end() ? -1 : static_cast<int>(found - kPlanes.begin());
}

std::string OriginPlaneId(int standardPlane) {
    return standardPlane >= 0 && standardPlane < 3 ? std::string(kPlanes[static_cast<std::size_t>(standardPlane)]) : std::string();
}

bool PlaceOnDatum(FeatureNode& sketch, const ICommandSession& session, std::string_view datumId) {
    if (const int plane = OriginPlaneOf(datumId); plane >= 0) {
        sketch.parameters[param::kPlane] = plane;
        return true;
    }
    const auto feature = session.GetFeature(datumId);
    if (!feature || feature->type != FeatureType::WorkPlane) {
        return false;
    }
    sketch.referenceFeatureId = feature->id;
    return true;
}

} // namespace spark3d::document
