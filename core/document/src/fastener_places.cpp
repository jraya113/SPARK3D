#include "spark3d/document/fastener_places.hpp"

#include "feature_support.hpp"
#include "hole_walls.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/fastener_stack.hpp"
#include "spark3d/kernel/solid_features.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <limits>
#include <map>
#include <span>
#include <utility>

namespace spark3d::document {

using namespace support;
using hole_walls::Body;
using hole_walls::HeadSeat;
using hole_walls::kOffAxis;
using hole_walls::kStraight;
using hole_walls::Span;
using hole_walls::Wall;

namespace {

constexpr double kTouching = 0.3; // Between parts that lie on each other
constexpr double kSame = 1.0e-3;

/// A hole that gets a bolt.
struct Hole {
    std::string bodyId;
    Wall wall;
    std::string face; // Under the head
    Vec3 up{};
    Vec3 top{}; // On that face, in the middle of the hole
    std::vector<std::string> under{}; // The bodies below this one, in order
};

double OffAxis(const Vec3& point, const Vec3& at, const Vec3& way) {
    const Vec3 off = point - at;
    return Length(off - way * Dot(off, way));
}

std::optional<Body> BodyOf(const ICommandSession& session, const std::string& id) {
    const auto shape = session.GetBodyShape(id);
    const auto bounds = session.GetBodyBoundingBox(id);
    return shape && bounds ? std::optional(Body{id, shape.value, session.ListFaces(id), bounds.value}) : std::nullopt;
}

/// The bodies and their holes that were looked at so far.
class Holes {
public:
    explicit Holes(const ICommandSession& session) : session_(session) {}

    struct Entry {
        std::optional<Body> body;
        std::vector<Wall> walls;
    };
    const Entry& Of(const std::string& bodyId) {
        const auto [at, isNew] = known_.try_emplace(bodyId);
        if (isNew) {
            auto& [body, walls] = at->second;
            body = BodyOf(session_, bodyId);
            if (body) {
                walls = hole_walls::WallsOf({*body});
            }
        }
        return at->second;
    }

    /// The narrowest wall of the hole that was picked, with the way out to the pick. Null without one.
    std::pair<const Wall*, Vec3> Find(const FastenerPick& pick) {
        const auto& [body, walls] = Of(pick.bodyId);
        if (!body) {
            return {};
        }
        if (const auto face = session_.ResolveFaceIndex(pick.bodyId, pick.itemId)) {
            const auto round = kernel::DescribeCylinderFace(body->shape, *face);
            const auto seat = SeatOnFace(body->shape, *face);
            if (!round || !seat || !kernel::IsHoleWall(body->shape, *face)) {
                return {};
            }
            const auto& axis = round.value.axis;
            const Vec3 middle = axis.origin + axis.direction * (0.5 * round.value.length);
            return {Narrowest(walls, middle, seat->place.normal, false), seat->place.normal};
        }
        const auto edge = session_.ResolveEdgeIndex(pick.bodyId, pick.itemId);
        const auto seat = edge ? SeatOnEdge(body->shape, *edge) : std::nullopt;
        if (!seat) {
            return {};
        }
        // An edge between two round faces does not say which way is out. The hole goes the other way.
        for (const Vec3 up : {seat->place.normal, seat->place.normal * -1.0}) {
            if (const auto* wall = Narrowest(walls, seat->place.origin, up, true)) {
                return {wall, up};
            }
        }
        return {};
    }

private:
    /// Of the walls around this axis that belong to one hole: with `isBelow` the one that begins at the
    /// edge at `at`, and otherwise the one around this point.
    static const Wall* Narrowest(const std::vector<Wall>& walls, const Vec3& at, const Vec3& up, bool isBelow) {
        std::vector<std::pair<double, const Wall*>> line; // By the depth where they begin
        for (const auto& wall : walls) {
            if (std::abs(Dot(wall.way, up)) > 1.0 - kStraight && OffAxis(wall.origin, at, up) < kOffAxis) {
                const double from = Dot(at - wall.origin, up) - 0.5 * wall.length;
                if (!isBelow || from + wall.length > kSame) {
                    line.emplace_back(from, &wall);
                }
            }
        }
        std::ranges::sort(line, {}, &std::pair<double, const Wall*>::first);
        const Wall* best = nullptr;
        double end = 0.0;
        bool hasPick = isBelow;
        for (const auto& [from, wall] : line) {
            if ((best || isBelow) && from > end + 3.0 * wall->radius) { // Less is a chamfer or a seat in between.
                if (hasPick) {
                    break;
                }
                best = nullptr;
            }
            end = best || isBelow ? std::max(end, from + wall->length) : from + wall->length;
            const bool isPick = !isBelow && from < 0.0 && from + wall->length > 0.0;
            hasPick = hasPick || isPick;
            const bool isNarrower = !best || wall->radius < best->radius - kSame;
            best = isNarrower || (isPick && wall->radius < best->radius + kSame) ? wall : best;
        }
        return hasPick ? best : nullptr;
    }

    const ICommandSession& session_;
    std::map<std::string, Entry> known_;
};

/// The hole with the face for its head, or nothing when no flat face is there.
std::optional<Hole> WithFace(const Body& body, const Wall& wall, const Vec3& out, bool isSideKnown, const FeatureNode& choices) {
    std::optional<Hole> best;
    for (const Vec3 up : {out, out * -1.0}) {
        const auto seat = hole_walls::SeatAt(body, wall, up);
        if (!seat) {
            continue;
        }
        const auto face = std::find_if(body.faces.begin(), body.faces.end(), [&](const auto& f) { return f.id == seat->face; });
        const Vec3 top = wall.origin + up * Dot(face->info.centroid - wall.origin, up);
        const bool isWanted = body.id == choices.targetBodyId && seat->face == choices.targetFaceId;
        if (!best || (isWanted && !isSideKnown)) {
            best = Hole{body.id, wall, seat->face, up, top};
        }
        if (isSideKnown) {
            break;
        }
    }
    return best;
}

/// True when a line with this much room around it meets a box in front of its start.
bool Meets(const Axis3& way, double room, const kernel::BoundingBox& box) {
    double from = 0.0;
    double to = std::numeric_limits<double>::max();
    const auto& [at, along] = way;
    for (const auto& [start, step, low, high] : {std::array{at.x, along.x, box.min.x, box.max.x}, std::array{at.y, along.y, box.min.y, box.max.y},
                                                 std::array{at.z, along.z, box.min.z, box.max.z}}) {
        if (std::abs(step) < 1.0e-9) {
            if (start < low - room || start > high + room) {
                return false;
            }
            continue;
        }
        const double first = (low - room - start) / step;
        const double second = (high + room - start) / step;
        from = std::max(from, std::min(first, second));
        to = std::min(to, std::max(first, second));
    }
    return from < to;
}

/// How deep a bolt goes in a body: to its first wall, or through both walls of a tube.
double EndIn(const Shape& body, const Axis3& way, const std::vector<Span>& spans) {
    double end = spans.front().to;
    for (std::size_t next = 1; next < spans.size(); ++next) {
        if (!kernel::IsWalledIn(body, way.origin + way.direction * (0.5 * (end + spans[next].from)), way.direction)) {
            break;
        }
        end = spans[next].to;
    }
    return end;
}

/// Bodies that a bolt never holds: other screws, nuts, washers and the like.
std::vector<std::string> FastenerBodies(const ICommandSession& session, const std::vector<BodySummary>& bodies) {
    std::vector<std::string> out;
    for (const auto& [id, fastener] : FastenersOf(session)) {
        if (fastener.group <= generators::LibraryGroup::Rings) {
            out.push_back(id);
        }
    }
    for (const auto& f : session.ListFeatures()) {
        if (f.type == FeatureType::BoltedJoint) {
            for (const auto& body : bodies) {
                if (body.id == f.outputBodyId || body.id.starts_with(f.outputBodyId + ".")) {
                    out.push_back(body.id);
                }
            }
        }
    }
    return out;
}

/// The bodies that lie on each other below the head. `wanted` are the only ones to look at, if any.
std::vector<std::string> Under(const Hole& hole, std::span<const Body> bodies, const std::vector<std::string>& wanted) {
    const Axis3 way{hole.top, hole.up * -1.0};
    const double around = 2.3 * hole.wall.radius; // Behind the wall of the hole
    double end = 0.0;
    std::vector<std::pair<Span, std::string>> found; // From where to where the bolt goes through each
    for (const auto& body : bodies) {
        const bool isOwn = body.id == hole.bodyId;
        const bool isWanted = wanted.empty() || std::find(wanted.begin(), wanted.end(), body.id) != wanted.end();
        if ((!isOwn && !isWanted) || !Meets(way, 0.5 * around, body.bounds)) {
            continue;
        }
        const auto spans = hole_walls::SpansUnder(body.shape, way, around);
        if (spans.empty()) {
            continue;
        }
        const double last = EndIn(body.shape, way, spans);
        if (isOwn) {
            end = last;
        } else {
            found.emplace_back(Span{spans.front().from, last}, body.id);
        }
    }
    std::ranges::sort(found, {}, [](const auto& f) { return f.first.from; });
    std::vector<std::string> under;
    for (const auto& [span, id] : found) {
        if (wanted.empty() && span.from > end + kTouching) {
            break; // What is further away is not part of the joint.
        }
        end = std::max(end, span.to);
        under.push_back(id);
    }
    return under;
}

bool IsSameHole(const Hole& a, const Hole& b) {
    const auto holds = [](const Hole& hole, const std::string& body) {
        return hole.bodyId == body || std::find(hole.under.begin(), hole.under.end(), body) != hole.under.end();
    };
    return std::abs(Dot(a.up, b.up)) > 1.0 - kStraight && OffAxis(b.top, a.top, a.up) < kOffAxis && (holds(a, b.bodyId) || holds(b, a.bodyId));
}

} // namespace

std::optional<double> HoleDiameter(const ICommandSession& session, const FastenerPick& pick) {
    Holes holes(session);
    const auto* wall = holes.Find(pick).first;
    return wall ? std::optional(2.0 * wall->radius) : std::nullopt;
}

std::optional<std::size_t> PickOfSameHole(const ICommandSession& session, const std::vector<FastenerPick>& picks, const FastenerPick& pick) {
    Holes holes(session);
    const auto* wall = holes.Find(pick).first;
    const auto same = std::ranges::find_if(picks, [&](const auto& other) { return wall && other.bodyId == pick.bodyId && holes.Find(other).first == wall; });
    return same == picks.end() ? std::nullopt : std::optional(static_cast<std::size_t>(same - picks.begin()));
}

const generators::BoltSize* BoltForHole(double diameter) {
    const generators::BoltSize* best = nullptr;
    for (const auto& size : generators::BoltSizes()) {
        const double off = std::abs(size.clearance - diameter);
        if (size.diameter <= diameter && off <= 0.12 * size.diameter + 0.2 && (!best || off < std::abs(best->clearance - diameter) - kTolerance)) {
            best = &size;
        }
    }
    return best;
}

std::vector<FastenerPick> EqualPlaces(const ICommandSession& session, const FastenerPick& pick) {
    std::vector<FastenerPick> out{pick};
    const auto shape = session.GetBodyShape(pick.bodyId);
    if (!shape) {
        return out;
    }
    const auto face = session.ResolveFaceIndex(pick.bodyId, pick.itemId);
    const int picked = face ? *face : session.ResolveEdgeIndex(pick.bodyId, pick.itemId).value_or(-1);
    if (picked < 0) {
        return out;
    }
    const auto seat = face ? SeatOnFace(shape.value, picked) : SeatOnEdge(shape.value, picked);
    if (!seat || seat->diameter <= 0.0) {
        return out;
    }
    std::vector<Vec3> middles{seat->place.origin};
    const auto add = [&](const std::string& id, const std::optional<Seat>& other) {
        if (other && std::abs(other->diameter - seat->diameter) < kSame && std::abs(other->innerDiameter - seat->innerDiameter) < kSame &&
            Dot(other->place.normal, seat->place.normal) > 1.0 - kStraight &&
            std::abs(Dot(other->place.origin - seat->place.origin, seat->place.normal)) < kSame &&
            // Two halves of one hole are one place.
            std::ranges::none_of(middles, [&](const Vec3& m) { return Length(m - other->place.origin) < kSame; })) {
            middles.push_back(other->place.origin);
            out.push_back({pick.bodyId, id});
        }
    };
    if (face) {
        const bool isHole = kernel::IsHoleWall(shape.value, picked);
        for (const auto& other : session.ListFaces(pick.bodyId)) {
            if (other.info.surfaceType == kernel::FaceSurfaceType::Cylinder && kernel::IsHoleWall(shape.value, other.currentIndex) == isHole) {
                add(other.id, SeatOnFace(shape.value, other.currentIndex));
            }
        }
        return out;
    }
    const auto faces = session.ListFaces(pick.bodyId);
    std::vector<int> aroundHoles; // The edges of the walls of holes
    for (const auto& other : faces) {
        if (other.info.surfaceType == kernel::FaceSurfaceType::Cylinder && kernel::IsHoleWall(shape.value, other.currentIndex)) {
            std::ranges::copy(kernel::EdgesOfFace(shape.value, other.currentIndex), std::back_inserter(aroundHoles));
        }
    }
    const auto isAtHole = [&](int index) { return std::ranges::find(aroundHoles, index) != aroundHoles.end(); };
    for (const auto& other : session.ListEdges(pick.bodyId)) {
        if (other.info.curveType == kernel::EdgeCurveType::Circle && std::abs(2.0 * other.info.radius - seat->diameter) < kSame &&
            isAtHole(other.currentIndex) == isAtHole(picked)) {
            add(other.id, SeatOnEdge(shape.value, other.currentIndex));
        }
    }
    return out;
}

kernel::Result<JointsInHoles> BoltedJointsIn(const ICommandSession& session, const FeatureNode& choices, const std::vector<FastenerPick>& picks) {
    using Out = kernel::Result<JointsInHoles>;
    Holes known(session);
    std::vector<Body> parts;
    std::vector<Body> screws;
    const auto summaries = session.ListBodies();
    const auto fasteners = FastenerBodies(session, summaries);
    for (const auto& body : summaries) {
        if (const auto shape = session.GetBodyShape(body.id); shape && !shape.value.IsNull()) {
            const bool isScrew = std::find(fasteners.begin(), fasteners.end(), body.id) != fasteners.end();
            (isScrew ? screws : parts).push_back({body.id, shape.value, {}, body.bounds});
        }
    }

    JointsInHoles out;
    std::vector<Hole> holes;
    std::vector<Hole> heads; // The first hole of each joint
    for (const auto& pick : picks) {
        const auto [wall, up] = known.Find(pick);
        const auto& body = known.Of(pick.bodyId).body;
        if (!wall || !body) {
            continue;
        }
        const bool isEdge = !session.ResolveFaceIndex(pick.bodyId, pick.itemId);
        auto hole = WithFace(*body, *wall, up, isEdge, choices);
        if (!hole) {
            return Out::Failure("There is no flat face for the head at one of the holes");
        }
        hole->under = Under(*hole, parts, choices.toolBodyIds);
        if (std::ranges::any_of(holes, [&](const Hole& other) { return IsSameHole(other, *hole); })) {
            continue;
        }
        holes.push_back(*hole);
        if (hole_walls::IsOccupied(screws, wall->origin, wall->way, -0.5 * wall->length, 0.5 * wall->length, wall->radius)) {
            ++out.filled;
            continue;
        }
        ++out.bolts;
        const auto same = std::ranges::find_if(heads, [&](const Hole& head) {
            return head.bodyId == hole->bodyId && head.under == hole->under && Dot(head.up, hole->up) > 1.0 - kStraight &&
                   std::abs(Dot(head.top - hole->top, hole->up)) < kSame;
        });
        if (same != heads.end()) {
            out.joints[static_cast<std::size_t>(same - heads.begin())].targetFaceIds.push_back(wall->face);
            continue;
        }
        heads.push_back(*hole);
        auto joint = choices;
        joint.targetBodyId = hole->bodyId;
        joint.targetFaceId = hole->face;
        joint.targetFaceIds = {wall->face};
        joint.toolBodyIds = hole->under;
        out.joints.push_back(std::move(joint));
    }
    if (holes.empty()) {
        return Out::Failure("Select round holes, by their edges or their walls");
    }
    if (out.joints.empty()) {
        return Out::Failure("These holes have their screws already");
    }
    return Out::Success(std::move(out));
}

} // namespace spark3d::document
