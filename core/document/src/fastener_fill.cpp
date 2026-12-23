#include "spark3d/document/fastener_fill.hpp"

#include "feature_support.hpp"
#include "spark3d/document/generated_parts.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/related_items.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <set>

namespace spark3d::document {

using namespace support;
using generators::BoltHead;
using generators::BoltSize;

namespace {

constexpr double kOffAxis = 0.1;   // Holes that are further apart are not one
constexpr double kTouching = 0.3;  // Between parts that lie on each other
constexpr double kStraight = 1.0e-4;

/// The wall of a round hole in one body.
struct Wall {
    std::size_t body = 0;
    std::string face;
    int index = -1;
    Vec3 origin{}; // In the middle of its length
    Vec3 way{};
    double radius = 0.0;
    double length = 0.0;
};

/// A wall in a stack of them, seen along the axis of the first one.
struct Level {
    const Wall* wall = nullptr;
    double from = 0.0;
    double to = 0.0;
};

struct Seat {
    std::string face; // Flat, under the head, or at the rim of a countersink
    double rim = 0.0; // The largest radius around the hole on that face
};

struct Body {
    std::string id;
    Shape shape;
    std::vector<FaceRef> faces;
    kernel::BoundingBox bounds{};
};

const FaceRef* FindFaceIn(const std::vector<FaceRef>& faces, const std::string& id) {
    const auto found = std::find_if(faces.begin(), faces.end(), [&](const auto& f) { return f.id == id; });
    return found == faces.end() ? nullptr : &*found;
}

double Extent(const Body& body, const Vec3& at, const Vec3& way) {
    // Far enough past the body in this direction.
    const Vec3 far{way.x > 0 ? body.bounds.max.x : body.bounds.min.x, way.y > 0 ? body.bounds.max.y : body.bounds.min.y,
                   way.z > 0 ? body.bounds.max.z : body.bounds.min.z};
    return Dot(far - at, way);
}

/// The flat face around one end of a hole, also behind a chamfer, a rounded rim or a countersink.
std::optional<Seat> SeatAt(const Body& body, const Wall& wall, const Vec3& up) {
    std::vector<int> ring{wall.index};
    std::set<int> seen{wall.index};
    for (int step = 0; step < 3; ++step) {
        std::vector<int> next;
        for (const int face : ring) {
            for (const int beside : kernel::NeighborFaces(body.shape, face)) {
                if (!seen.insert(beside).second) {
                    continue;
                }
                const auto known = std::find_if(body.faces.begin(), body.faces.end(), [&](const auto& f) { return f.currentIndex == beside; });
                if (known == body.faces.end()) {
                    continue;
                }
                const auto& info = known->info;
                if (info.surfaceType == kernel::FaceSurfaceType::Plane) {
                    if (Dot(info.normal, up) > 1.0 - kStraight && Dot(info.centroid - wall.origin, up) > 0.0) {
                        Seat seat{known->id, wall.radius};
                        for (const auto& edge : KernelAdapter::EnumerateEdges(body.shape)) {
                            const Vec3 off = edge.center - wall.origin;
                            const bool isAround = edge.radius > 0.0 && Length(off - up * Dot(off, up)) < kOffAxis &&
                                                  std::abs(Dot(edge.center - info.centroid, up)) < 1.0e-3;
                            // A counterbore ends at a wall further out, which is no part of the seat.
                            if (isAround && step > 0) {
                                seat.rim = seat.rim > wall.radius ? std::min(seat.rim, edge.radius) : edge.radius;
                            }
                        }
                        return seat;
                    }
                } else if (info.surfaceType == kernel::FaceSurfaceType::Cone || info.surfaceType == kernel::FaceSurfaceType::Torus) {
                    next.push_back(beside);
                }
            }
        }
        ring = std::move(next);
    }
    return std::nullopt;
}

std::vector<Wall> WallsOf(const std::vector<Body>& bodies) {
    std::vector<Wall> out;
    for (std::size_t b = 0; b < bodies.size(); ++b) {
        for (const auto& face : bodies[b].faces) {
            if (face.info.surfaceType != kernel::FaceSurfaceType::Cylinder || !kernel::IsHoleWall(bodies[b].shape, face.currentIndex)) {
                continue;
            }
            const auto round = kernel::DescribeCylinderFace(bodies[b].shape, face.currentIndex);
            if (!round || round.value.radius < 1.0 || round.value.radius > 25.0) {
                continue;
            }
            // Less than half around is a rounded corner. Two halves count as one.
            const double full = 2.0 * std::numbers::pi * round.value.radius * round.value.length;
            if (face.info.area < 0.45 * full) {
                continue;
            }
            Wall wall{b, face.id, face.currentIndex, {}, UnitOr(round.value.axis.direction, {0, 0, 1}), round.value.radius, round.value.length};
            wall.origin = round.value.axis.origin + wall.way * (0.5 * wall.length);
            const bool isKnown = std::any_of(out.begin(), out.end(), [&](const Wall& w) {
                const Vec3 off = wall.origin - w.origin;
                return w.body == b && std::abs(w.radius - wall.radius) < 1.0e-3 && Length(off) < 1.0e-3;
            });
            if (!isKnown) {
                out.push_back(std::move(wall));
            }
        }
    }
    return out;
}

bool Fits(const BoltSize& size, FastenerFillOptions::Sizes sizes) {
    return sizes == FastenerFillOptions::Sizes::Automatic || size.inch == (sizes == FastenerFillOptions::Sizes::Inch);
}

/// The size whose hole is nearest to this one, or nothing.
const BoltSize* SizeFor(double hole, bool isTapped, FastenerFillOptions::Sizes sizes) {
    const BoltSize* best = nullptr;
    double least = 0.0;
    for (const auto& size : generators::BoltSizes()) {
        const double wanted = isTapped ? generators::TapDrill(size) : size.clearance;
        const double off = std::abs(wanted - hole);
        const double most = isTapped ? 0.35 * size.pitch : 0.12 * size.diameter + 0.2;
        if (Fits(size, sizes) && off <= most && (isTapped || hole >= size.diameter) && (!best || off < least - 1.0e-6)) {
            best = &size;
            least = off;
        }
    }
    return best;
}

bool IsOccupied(const std::vector<Body>& all, const Vec3& at, const Vec3& way, double from, double to, double radius) {
    const auto core = KernelAdapter::MakeCylinder(0.5 * radius, to - from, {at + way * from, way});
    if (!core) {
        return false;
    }
    const auto box = KernelAdapter::ComputeBoundingBox(core.value);
    for (const auto& body : all) {
        const auto& b = body.bounds;
        if (box && (b.min.x > box.value.max.x || b.max.x < box.value.min.x || b.min.y > box.value.max.y || b.max.y < box.value.min.y ||
                    b.min.z > box.value.max.z || b.max.z < box.value.min.z)) {
            continue;
        }
        const auto shared = KernelAdapter::Boolean(body.shape, core.value, kernel::BooleanOp::Common);
        if (shared && Volume(shared.value) > 0.02 * radius * radius * (to - from)) {
            return true;
        }
    }
    return false;
}

} // namespace

FastenerPlan PlanFasteners(const ICommandSession& session, const FastenerFillOptions& options) {
    FastenerPlan plan;
    std::vector<Body> bodies;
    for (const auto& body : session.ListBodies()) {
        if (const auto shape = session.GetBodyShape(body.id); shape && SolidCount(shape.value) > 0) {
            bodies.push_back({body.id, shape.value, session.ListFaces(body.id), body.bounds});
        }
    }
    const auto walls = WallsOf(bodies);
    std::vector<bool> used(walls.size(), false);
    struct Group {
        FeatureNode joint;
        Vec3 up{};
        double height = 0.0;
        const BoltSize* size = nullptr;
    };
    std::vector<Group> groups;
    for (std::size_t first = 0; first < walls.size(); ++first) {
        if (used[first]) {
            continue;
        }
        // All walls around the same axis, from one end to the other.
        const Vec3 way = walls[first].way;
        const Vec3 at = walls[first].origin;
        std::vector<std::pair<std::size_t, Level>> line;
        for (std::size_t i = first; i < walls.size(); ++i) {
            const Vec3 off = walls[i].origin - at;
            if (!used[i] && std::abs(Dot(walls[i].way, way)) > 1.0 - kStraight && Length(off - way * Dot(off, way)) < kOffAxis) {
                const double middle = Dot(off, way);
                line.push_back({i, {&walls[i], middle - 0.5 * walls[i].length, middle + 0.5 * walls[i].length}});
            }
        }
        std::sort(line.begin(), line.end(), [](const auto& a, const auto& b) { return a.second.from < b.second.from; });
        // Those that lie on each other, up to the first gap. Seats and chamfers of the same body may lie between.
        std::vector<Level> levels;
        bool hasFirst = false;
        for (const auto& [i, level] : line) {
            const double gap = levels.empty() ? 0.0 : level.from - levels.back().to;
            const bool isNext = levels.empty() || gap < kTouching || (gap < 3.0 * level.wall->radius && [&]() {
                // A chamfer or a sink between two walls
                const Body& own = bodies[level.wall->body];
                const Body& before = bodies[levels.back().wall->body];
                return -Extent(own, at, way * -1.0) - Extent(before, at, way) < kTouching;
            }());
            if (!isNext) {
                if (hasFirst) {
                    break;
                }
                levels.clear();
            }
            levels.push_back(level);
            hasFirst = hasFirst || i == first;
        }
        for (const auto& [i, level] : line) {
            used[i] = used[i] || std::any_of(levels.begin(), levels.end(), [&](const Level& l) { return l.wall == level.wall; });
        }
        // The narrowest wall of each body, in order.
        std::vector<Level> narrow;
        for (const auto& level : levels) {
            const auto same = std::find_if(narrow.begin(), narrow.end(), [&](const Level& l) { return l.wall->body == level.wall->body; });
            if (same == narrow.end()) {
                narrow.push_back(level);
            } else if (level.wall->radius < same->wall->radius) {
                *same = level;
            }
        }
        const bool isWanted = options.bodyIds.empty() || std::any_of(narrow.begin(), narrow.end(), [&](const Level& l) {
                                  return std::find(options.bodyIds.begin(), options.bodyIds.end(), bodies[l.wall->body].id) != options.bodyIds.end();
                              });
        if (narrow.size() < 2 || !isWanted) {
            continue;
        }
        double least = narrow.front().wall->radius;
        for (const auto& level : narrow) {
            least = std::min(least, level.wall->radius);
        }
        if (IsOccupied(bodies, at, way, levels.front().from, levels.back().to, least)) {
            ++plan.filled;
            continue;
        }

        // The head goes to the end with a seat, away from a hole for a thread, and otherwise up.
        struct Choice {
            const BoltSize* size = nullptr;
            bool isTapped = false;
            BoltHead head{};
            Seat seat{};
            int worth = -1;
            bool isForward = true;
            bool isBored = false;
        } best;
        for (const bool isForward : {true, false}) {
            const Level& top = isForward ? narrow.front() : narrow.back();
            const Level& last = isForward ? narrow.back() : narrow.front();
            const Vec3 up = isForward ? way * -1.0 : way;
            const auto seat = SeatAt(bodies[top.wall->body], *top.wall, up);
            if (!seat) {
                continue;
            }
            Choice now;
            now.seat = *seat;
            now.isForward = isForward;
            now.head = options.head;
            double through = 1.0e9; // The narrowest hole that the shank has to pass
            for (const auto& level : narrow) {
                through = &level == &last ? through : std::min(through, 2.0 * level.wall->radius);
            }
            now.size = SizeFor(2.0 * last.wall->radius, true, options.sizes);
            now.isTapped = now.size && now.size->diameter <= through + 1.0e-6 && now.size->clearance > 2.0 * last.wall->radius &&
                           through - now.size->clearance < 0.2 * now.size->diameter + 0.3;
            if (!now.isTapped) {
                now.size = SizeFor(2.0 * least, false, options.sizes);
            }
            if (!now.size) {
                continue;
            }
            now.worth = (now.isTapped ? 8 : 0) + (up.z > 0.5 || (std::abs(up.z) <= 0.5 && up.x + up.y > 0.0) ? 1 : 0);
            now.isBored = std::any_of(levels.begin(), levels.end(), [&](const Level& l) {
                return l.wall->body == top.wall->body && 2.0 * l.wall->radius >= now.size->socketDiameter && l.wall != top.wall &&
                       (isForward ? l.to <= top.from + kTouching : l.from >= top.to - kTouching);
            });
            if (now.isBored) {
                now.head = BoltHead::Socket;
                now.worth += 4;
            } else if (2.0 * seat->rim > 0.8 * now.size->sinkDiameter && now.size->sinkKey > 0.0) {
                now.head = BoltHead::Countersunk;
                now.worth += 4;
            } else if (now.head == BoltHead::Countersunk && now.size->sinkKey <= 0.0) {
                now.head = BoltHead::Hex;
            }
            if (now.worth > best.worth) {
                best = now;
            }
        }
        if (!best.size) {
            ++plan.skipped;
            continue;
        }

        const Level& top = best.isForward ? narrow.front() : narrow.back();
        FeatureNode joint;
        joint.type = FeatureType::BoltedJoint;
        joint.name = "Bolted Joint";
        joint.targetBodyId = bodies[top.wall->body].id;
        joint.targetFaceId = best.seat.face;
        joint.targetFaceIds = {top.wall->face};
        for (const auto& level : narrow) {
            if (level.wall->body != top.wall->body) {
                joint.toolBodyIds.push_back(bodies[level.wall->body].id);
            }
        }
        if (!best.isForward) {
            std::reverse(joint.toolBodyIds.begin(), joint.toolBodyIds.end());
        }
        joint.parameters = {{param::kKind, static_cast<double>(best.head)},
                            {param::kDiameter, best.size->diameter},
                            {param::kEnd, static_cast<double>(best.isTapped ? BoltEnd::ThreadedHole : BoltEnd::Nut)}};
        // A washer needs room beside a counterbore wall.
        if (best.isBored) {
            joint.parameters[param::kHeadWasher] = 0.0;
        }
        const auto& seatFace = *FindFaceIn(bodies[top.wall->body].faces, best.seat.face);
        const Vec3 up = seatFace.info.normal;
        const double height = Dot(seatFace.info.centroid, up);
        ++plan.bolts;
        const auto same = std::find_if(groups.begin(), groups.end(), [&](const Group& g) {
            return g.size == best.size && g.joint.targetBodyId == joint.targetBodyId && g.joint.toolBodyIds == joint.toolBodyIds &&
                   g.joint.parameters == joint.parameters && Dot(g.up, up) > 1.0 - kStraight && std::abs(g.height - height) < 1.0e-3;
        });
        if (same != groups.end()) {
            same->joint.targetFaceIds.push_back(top.wall->face);
        } else {
            groups.push_back({std::move(joint), up, height, best.size});
        }
    }
    for (auto& group : groups) {
        plan.joints.push_back(std::move(group.joint));
    }
    return plan;
}

} // namespace spark3d::document
