#include "spark3d/document/constraint_items.hpp"

#include "feature_support.hpp"
#include "held_item.hpp"
#include "joint_origin.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/datums.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace spark3d::document {

using assembly::ConstraintKind;
using Form = assembly::Datum::Form;
using Found = kernel::Result<assembly::Datum>;

namespace {

constexpr std::array<std::pair<EdgePoint, std::string_view>, 4> kPoints{
    std::pair{EdgePoint::Start, "start"}, std::pair{EdgePoint::Middle, "middle"}, std::pair{EdgePoint::End, "end"},
    std::pair{EdgePoint::Center, "center"}};

Found AtDatum(DatumKind kind, const kernel::Plane3& at) {
    const Form form = kind == DatumKind::Plane ? Form::Plane : kind == DatumKind::Axis ? Form::Axis : Form::Point;
    return Found::Success({form, at.origin, at.normal, at.xDir, 0.0});
}

/// A plane, axis or point of the origin.
std::optional<Found> OnOrigin(std::string_view id) {
    for (int i = 0; i < 3; ++i) {
        const kernel::Vec3 along = support::AxisDirection(i);
        if (id == OriginPlaneId(i)) {
            return AtDatum(DatumKind::Plane, support::OriginPlane(i));
        }
        if (id == std::array{"origin/x", "origin/y", "origin/z"}[static_cast<std::size_t>(i)]) {
            return AtDatum(DatumKind::Axis, {{}, along, support::AnyPerpendicular(along)});
        }
    }
    return id == "origin/center" ? std::optional(AtDatum(DatumKind::Point, {})) : std::nullopt;
}

/// A frame at a point of an edge, which looks along `around` when a face says so.
Found AtPoint(const kernel::Shape& shape, int edgeIndex, std::string_view point, const assembly::Datum* around, bool forJoint) {
    const auto edges = kernel::KernelAdapter::EnumerateEdges(shape);
    const auto edge = std::find_if(edges.begin(), edges.end(), [&](const auto& e) { return e.index == edgeIndex; });
    if (edge == edges.end()) {
        return Found::Failure("The edge is not there any more");
    }
    const bool round = edge->curveType == kernel::EdgeCurveType::Circle;
    if (point == "center" && !round) {
        return Found::Failure("Only a round edge has a center");
    }
    assembly::Datum out;
    out.form = forJoint ? Form::Circle : Form::Point;
    out.point = point == "start" ? edge->start : point == "end" ? edge->end : point == "center" ? edge->center : edge->midpoint;
    const kernel::Vec3 along{edge->end.x - edge->start.x, edge->end.y - edge->start.y, edge->end.z - edge->start.z};
    out.direction = around ? around->direction : support::UnitOr(round ? edge->axis : along, {0.0, 0.0, 1.0});
    out.xDir = around && !round ? support::UnitOr(along, {1.0, 0.0, 0.0}) : support::AnyPerpendicular(out.direction);
    return Found::Success(out);
}

} // namespace

std::string PointOnItem(std::string_view itemId, std::string_view edgeId, EdgePoint point) {
    const auto mark = edgeId.find("/edge/");
    const auto own = mark == std::string_view::npos ? edgeId : edgeId.substr(mark + 6);
    const auto name = std::find_if(kPoints.begin(), kPoints.end(), [&](const auto& p) { return p.first == point; });
    return WithoutPoint(itemId) + '#' + std::string(own) + ':' + std::string(name->second);
}

std::string WithoutPoint(std::string_view itemId) {
    return std::string(itemId.substr(0, itemId.find('#')));
}

std::string PartDatumId(std::string_view bodyId, std::string_view datumId) {
    return std::string(bodyId) + "/datum/" + std::string(datumId);
}

std::string BodyOfItem(std::string_view itemId) {
    for (const std::string_view mark : {"/face/", "/edge/", "/datum/"}) {
        if (const auto at = itemId.find(mark); at != std::string_view::npos) {
            return std::string(itemId.substr(0, at));
        }
    }
    const bool own = itemId.starts_with("origin/") || itemId.find('/') == std::string_view::npos;
    return own ? std::string() : std::string(itemId.substr(0, itemId.find('/')));
}

Found HeldItem(const std::vector<FeatureNode>& features, const std::function<BodyView(std::string_view)>& findBody,
               const ComponentPart* part, const std::string& bodyId, const std::string& itemId, bool forJoint) {
    if (bodyId.empty()) {
        if (const auto origin = OnOrigin(itemId)) {
            return *origin;
        }
        const auto f = std::find_if(features.begin(), features.end(), [&](const auto& each) { return each.id == itemId; });
        if (f == features.end() || !IsWorkFeature(f->type)) {
            return Found::Failure("The work feature is not there any more");
        }
        if (f->suppressed || f->rolledBack) {
            return Found::Failure("'" + f->name + "' is switched off");
        }
        FeatureContext context;
        context.findBody = findBody;
        context.earlierFeatures = features;
        const auto place = f->type == FeatureType::WorkPlane  ? support::WorkPlaneOf(*f, context)
                           : f->type == FeatureType::WorkAxis ? support::WorkAxisOf(*f, context)
                                                              : support::WorkPointOf(*f, context);
        return place ? AtDatum(f->type == FeatureType::WorkPlane  ? DatumKind::Plane
                                 : f->type == FeatureType::WorkAxis ? DatumKind::Axis
                                                                    : DatumKind::Point,
                                 place.value)
                     : Found::Failure(place.error);
    }
    if (const std::string own = PartDatumId(bodyId, {}); itemId.starts_with(own)) {
        const std::string id = itemId.substr(own.size());
        if (const auto origin = OnOrigin(id)) {
            return *origin;
        }
        if (part) {
            for (const auto& datum : part->workFeatures) {
                if (datum.id == id) {
                    return AtDatum(datum.kind, datum.place);
                }
            }
        }
        return Found::Failure("The work feature is not in the part any more");
    }
    const BodyView body = part ? BodyView{} : findBody(bodyId);
    const auto find = [&](const std::string& id) { return part ? FindItem(*part, bodyId, id) : FindItem(body, id); };
    const auto item = find(WithoutPoint(itemId));
    auto whole = DatumOf(item);
    const auto mark = itemId.find('#');
    if (mark == std::string::npos) {
        return whole;
    }
    const auto split = itemId.rfind(':');
    if (!item || split == std::string::npos || split < mark) {
        return item ? Found::Failure("The point is not there any more") : Found::Failure(item.error);
    }
    const auto edge = item.value.isEdge ? item : find(bodyId + "/edge/" + itemId.substr(mark + 1, split - mark - 1));
    if (!edge) {
        return Found::Failure(edge.error);
    }
    const bool onFace = !item.value.isEdge && whole && whole.value.form == Form::Plane;
    return AtPoint(*edge.value.shape, edge.value.index, std::string_view(itemId).substr(split + 1), onFace ? &whole.value : nullptr, forJoint);
}

bool ItemNeedsBodies(const std::vector<FeatureNode>& features, const std::string& itemId) {
    const auto f = std::find_if(features.begin(), features.end(), [&](const auto& each) { return each.id == itemId; });
    return f != features.end() && (!f->targetBodyId.empty() || !f->toolBodyId.empty() || !f->referenceFeatureIds.empty() || !f->referenceFeatureId.empty());
}

Found FindHeldItem(const ICommandSession& session, const std::string& bodyId, const std::string& itemId, bool forJoint) {
    const auto features = session.ListFeatures();
    const auto placed = std::find_if(features.begin(), features.end(), [&](const auto& f) {
        return f.type == FeatureType::Component && f.outputBodyId == bodyId;
    });
    const ComponentPart* part = placed == features.end() ? nullptr : placed->component.get();
    // The bodies live as long as the last one that was asked for.
    kernel::Shape shape;
    std::vector<FaceRef> faces;
    std::vector<EdgeRef> edges;
    const auto findBody = [&](std::string_view id) {
        const auto found = session.GetBodyShape(id);
        if (!found) {
            return BodyView{};
        }
        shape = found.value;
        faces = session.ListFaces(id);
        edges = session.ListEdges(id);
        return BodyView{&shape, &faces, &edges};
    };
    auto datum = HeldItem(features, findBody, part, bodyId, itemId, forJoint);
    if (datum && part) {
        const auto frame = FromPlace(placed->plane, {datum.value.point, datum.value.direction, datum.value.xDir});
        datum.value.point = frame.origin;
        datum.value.direction = frame.normal;
        datum.value.xDir = frame.xDir;
    }
    return datum;
}

ConstraintKind SuggestConstraint(const assembly::Datum& first, const assembly::Datum& second) {
    const bool points = first.form == Form::Point || second.form == Form::Point;
    if (first.form == Form::Circle && second.form == Form::Circle) {
        return ConstraintKind::Insert;
    }
    const auto isRound = [](const assembly::Datum& d) { return d.radius > 0.0; };
    if ((first.form == Form::Plane && isRound(second)) || (second.form == Form::Plane && isRound(first))) {
        return ConstraintKind::Tangent;
    }
    const auto isFlat = [](const assembly::Datum& d) { return d.form == Form::Plane || d.form == Form::Circle; };
    if (!points && isFlat(first) && isFlat(second)) {
        // The parts turn as little as they can.
        const auto& a = first.direction;
        const auto& b = second.direction;
        return a.x * b.x + a.y * b.y + a.z * b.z > 0.5 ? ConstraintKind::Flush : ConstraintKind::Mate;
    }
    return ConstraintKind::Mate;
}

std::optional<FeatureNode> HoldOnSeat(const ICommandSession& session, const std::string& itemId, const std::string& bodyId) {
    const auto features = session.ListFeatures();
    const auto part = std::find_if(features.begin(), features.end(), [&](const auto& f) {
        return f.type == FeatureType::Component && f.outputBodyId == bodyId;
    });
    if (part == features.end()) {
        return std::nullopt;
    }
    const std::string seat = BodyOfItem(itemId);
    const auto& at = part->plane.origin;
    const auto edges = session.ListEdges(seat);
    // A round face holds the part at one of its ends.
    const auto rim = std::find_if(edges.begin(), edges.end(), [&](const auto& e) {
        const auto& c = e.info.center;
        return e.info.curveType == kernel::EdgeCurveType::Circle && (e.id == itemId || itemId.starts_with(seat + "/face/")) &&
               std::hypot(c.x - at.x, c.y - at.y, c.z - at.z) < 1.0e-3;
    });
    if (rim == edges.end()) {
        return std::nullopt;
    }
    const std::string own = PartDatumId(bodyId, OriginPlaneId(2)); // Where standard parts sit
    const auto held = FindHeldItem(session, seat, rim->id, false);
    const auto holds = FindHeldItem(session, bodyId, own, false);
    if (!held || !holds) {
        return std::nullopt;
    }
    const auto& out = held.value.direction;
    const auto& n = holds.value.direction;
    FeatureNode f;
    f.type = FeatureType::Constraint;
    f.name = "Insert";
    f.toolBodyId = seat;
    f.toolFaceId = rim->id;
    f.targetBodyId = bodyId;
    f.targetFaceId = own;
    f.parameters = {{param::kKind, static_cast<double>(ConstraintKind::Insert)},
                    {param::kFlipped, out.x * n.x + out.y * n.y + out.z * n.z > 0.0 ? 1.0 : 0.0}};
    return f;
}

bool HoldsOnSeat(const FeatureNode& f, std::string_view bodyId) {
    const auto kind = f.parameters.find(param::kKind);
    return f.type == FeatureType::Constraint && f.targetBodyId == bodyId && kind != f.parameters.end() &&
           kind->second == static_cast<double>(ConstraintKind::Insert) && f.targetFaceId == PartDatumId(bodyId, OriginPlaneId(2));
}

} // namespace spark3d::document
