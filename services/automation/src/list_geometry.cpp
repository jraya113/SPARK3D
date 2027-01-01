#include "list_geometry.hpp"

#include "spark3d/kernel/measure.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/kernel/space_curves.hpp"

#include <algorithm>
#include <array>
#include <set>

namespace spark3d::services::automation {

using namespace document;

namespace {

constexpr std::array kSurfaceNames{"plane", "cylinder", "cone", "sphere", "torus", "spline", "bezier", "other"};
constexpr std::array kCurveNames{"line", "circle", "other"};

/// The body of a face or an edge with an ID such as body_1/face/2, when the arguments name none
std::string BodyAround(const json& arguments, const char* neighbour, const ICommandSession& session) {
    if (!arguments.contains("body") && arguments.contains(neighbour)) {
        const auto id = TextOf(arguments, neighbour);
        if (const auto slash = id.find('/'); slash != std::string::npos) {
            return FindBody(id.substr(0, slash), session);
        }
    }
    return BodyOf(arguments, session);
}

/// The edges around the face in the arguments, or none when there is no such field. Lines on which a round face closes are no
/// edges that anyone sees.
std::optional<std::set<int>> EdgesAround(const json& arguments, const std::string& body, const ICommandSession& session) {
    if (!arguments.contains("face")) {
        return std::nullopt;
    }
    const auto name = TextOf(arguments, "face");
    const auto face = session.ResolveFaceIndex(body, FindFace(body, name, session));
    const auto shape = session.GetBodyShape(body);
    if (!face || !shape) {
        throw ApiError("There is no face '" + name + "' on " + body);
    }
    std::set<int> around;
    for (const int edge : kernel::EdgesOfFace(shape.value, *face)) {
        if (!kernel::IsSeam(shape.value, *face, edge)) {
            around.insert(edge);
        }
    }
    return around;
}

} // namespace

json BoxToJson(const kernel::BoundingBox& box) {
    return {{"min", ToJson(box.min)}, {"max", ToJson(box.max)}, {"size", ToJson({box.SizeX(), box.SizeY(), box.SizeZ()})}};
}

std::string TextOf(const json& arguments, const char* name) {
    const auto it = arguments.find(name);
    if (it == arguments.end() || !it->is_string()) {
        throw ApiError(std::string("'") + name + "' is missing or is not a text");
    }
    return it->get<std::string>();
}

/// The named body, or the only one there is.
std::string BodyOf(const json& arguments, const ICommandSession& session) {
    if (arguments.contains("body")) {
        return FindBody(TextOf(arguments, "body"), session);
    }
    const auto bodies = session.ListBodies();
    if (bodies.size() != 1) {
        throw ApiError(bodies.empty() ? "There is no body yet" : "Say which body");
    }
    return bodies.front().id;
}

json ListFaces(ICommandSession& session, const json& arguments) {
    const auto body = BodyAround(arguments, "edge", session);
    const auto shape = session.GetBodyShape(body);
    std::optional<int> edge;
    if (arguments.contains("edge")) {
        const auto name = TextOf(arguments, "edge");
        edge = session.ResolveEdgeIndex(body, name);
        if (!edge || !shape) {
            throw ApiError("There is no edge '" + name + "' on " + body);
        }
    }
    json list = json::array();
    for (const auto& face : session.ListFaces(body)) {
        if (edge) {
            const auto around = kernel::EdgesOfFace(shape.value, face.currentIndex);
            if (std::find(around.begin(), around.end(), *edge) == around.end()) {
                continue;
            }
        }
        const auto& info = face.info;
        json j{{"id", face.id}, {"body", body}, {"kind", kSurfaceNames.at(static_cast<std::size_t>(info.surfaceType))}, {"center", ToJson(info.centroid)}, {"normal", ToJson(info.normal)}, {"area", Tidy(info.area)}, {"box", BoxToJson(info.bounds)}};
        if (info.surfaceType == kernel::FaceSurfaceType::Cylinder && shape) {
            if (const auto round = kernel::DescribeCylinderFace(shape.value, face.currentIndex)) {
                j["radius"] = Tidy(round.value.radius);
                j["axis"] = {{"origin", ToJson(round.value.axis.origin)}, {"direction", ToJson(round.value.axis.direction)}};
            }
        }
        list.push_back(std::move(j));
    }
    return list;
}

json EdgeToJson(const kernel::EdgeInfo& info, const kernel::Shape& body) {
    const auto middle = kernel::PointOnEdge(body, info.index, 0.5); // The center of mass of a bent edge lies beside it.
    json j{{"kind", kCurveNames.at(static_cast<std::size_t>(info.curveType))}, {"length", Tidy(info.length)}, {"start", ToJson(info.start)}, {"middle", ToJson(middle ? middle.value : info.midpoint)}, {"end", ToJson(info.end)}};
    if (info.curveType == kernel::EdgeCurveType::Circle) {
        j["radius"] = Tidy(info.radius);
        j["center"] = ToJson(info.center);
        j["axis"] = ToJson(info.axis);
    }
    return j;
}

json ListEdges(ICommandSession& session, const json& arguments) {
    const auto body = BodyAround(arguments, "face", session);
    const auto around = EdgesAround(arguments, body, session);
    const auto shape = session.GetBodyShape(body);
    json list = json::array();
    for (const auto& edge : session.ListEdges(body)) {
        if (around && !around->contains(edge.currentIndex)) {
            continue;
        }
        json j = EdgeToJson(edge.info, shape ? shape.value : kernel::Shape());
        j["id"] = edge.id;
        j["body"] = body;
        list.push_back(std::move(j));
    }
    return list;
}

} // namespace spark3d::services::automation
