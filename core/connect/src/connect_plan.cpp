#include "connect_parts.hpp"
#include "course.hpp"
#include "free_space.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/kernel/occt_shape.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <optional>
#include <set>
#include <utility>
#include <vector>

// Where the arms and the plate of the solid go.
namespace spark3d::connect::connecting {

namespace {

constexpr double kPi = std::numbers::pi;

std::vector<Vec3> Reversed(std::vector<Vec3> points) {
    std::reverse(points.begin(), points.end());
    return points;
}

/// The direction in which a set of points is thinnest.
Vec3 ThinDirection(const std::vector<Vec3>& points, const Vec3& usual) {
    // Two points and their directions span the plane best where the cross product is longest.
    Vec3 best{};
    for (std::size_t i = 1; i < points.size(); ++i) {
        for (std::size_t j = i + 1; j < points.size(); ++j) {
            Vec3 normal = Cross(points[i] - points[0], points[j] - points[0]);
            if (Dot(normal, best) < 0.0) {
                normal = normal * -1.0;
            }
            best = best + normal;
        }
    }
    double size = 0.0;
    for (const auto& p : points) {
        size = std::max(size, Length(p - points[0]));
    }
    return Length(best) > 1.0e-3 * size * size ? Unit(best) : usual;
}

/// Lets the flat arms keep one direction, as far as none of them would have to twist.
void SetFlat(Plan& plan) {
    for (auto& arm : plan.arms) {
        bool fits = true;
        for (int i = 0; i <= 20; ++i) {
            fits = fits && Length(Across(*plan.flat, arm.course.Direction(arm.course.Total() * i / 20.0))) > 0.5;
        }
        if (fits) {
            arm.flat = plan.flat;
        }
    }
}

/// How far from the middle of a hub the arms have to end, so that they do not run into each other, and how
/// large the hub has to be to hide their ends. `into` are the directions of the arms, `wide` is half the width
/// of an arm, and `far` the distance from its middle line to the farthest point of its end.
struct HubSize {
    double trim = 0.0;
    double radius = 0.0;
};

HubSize SizeOfHub(const std::vector<Vec3>& into, double wide, double distant, double growth) {
    double least = kPi;
    for (std::size_t i = 0; i < into.size(); ++i) {
        for (std::size_t j = i + 1; j < into.size(); ++j) {
            least = std::min(least, std::acos(std::clamp(Dot(into[i], into[j]), -1.0, 1.0)));
        }
    }
    constexpr double kCover = 1.06, kMost = 2.3;
    HubSize size;
    size.trim = std::max(wide / std::tan(std::max(0.5 * least, 0.05)), 0.4 * wide);
    size.radius = kCover * std::hypot(size.trim, distant);
    if (size.radius > kMost * distant) { // The arms run into each other outside of it then.
        size.radius = kMost * distant;
        size.trim = std::sqrt(size.radius * size.radius / (kCover * kCover) - distant * distant);
    }
    size.radius *= growth;
    return size;
}

} // namespace

Result<Plan> MakePlan(const std::vector<FaceToConnect>& faces, const std::vector<Shape>& avoid, const ConnectSpec& spec, const Variant& variant) {
    using Out = Result<Plan>;
    Plan plan;
    std::vector<Vec3> middles;
    for (const auto& face : faces) {
        const auto middle = MiddleOf(face);
        if (!middle) {
            return Out::Failure(middle.error);
        }
        middles.push_back(middle.value);
    }
    for (std::size_t i = 0; i < faces.size(); ++i) {
        Vec3 towards{};
        for (std::size_t j = 0; j < faces.size(); ++j) {
            towards = towards + (j == i ? Vec3{} : middles[j] * (1.0 / static_cast<double>(faces.size() - 1)));
        }
        auto terminal = MakeTerminal(faces[i], towards);
        if (!terminal) {
            return Out::Failure(terminal.error);
        }
        plan.terminals.push_back(std::move(terminal.value));
    }
    auto& terminals = plan.terminals;
    const std::size_t count = terminals.size();
    plan.sinks.assign(count, 0.0);
    double least = terminals.front().reach, mean = 0.0;
    for (const auto& t : terminals) {
        least = std::min(least, t.reach);
        mean += t.reach / static_cast<double>(count);
    }
    const ConnectStyle style = spec.style;
    // The arms of a plate are thinner.
    const double share = (0.18 + 0.55 * std::clamp(spec.amount, 0.0, 1.0)) * (style == ConnectStyle::Web ? 0.75 : 1.0);
    plan.radius = share * std::min(mean, 2.0 * least);
    plan.isTight = !avoid.empty();
    plan.rodRadius = std::max((plan.isTight ? 0.17 : 0.24) * plan.radius, 1.0e-3);
    plan.girderRadius = (plan.isTight ? 1.0 : 1.3) * plan.radius;
    const auto radiusAt = [&](std::size_t i) { return share * std::min(terminals[i].reach, 2.0 * least); };
    // How far the widest part of an arm is from its middle line
    const double widest = style == ConnectStyle::FlatArms ? 1.25 : 1.0;

    // The room to look for ways in
    Vec3 low = terminals.front().center, high = low;
    const auto include = [&](const Vec3& p) {
        low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
        high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
    };
    for (const auto& t : terminals) {
        for (const auto& p : t.outline) {
            include(p);
        }
    }
    std::vector<kernel::Triangles> meshes;
    for (std::size_t i = 0; i < avoid.size(); ++i) {
        auto solid = MakeSolid(avoid[i]);
        auto mesh = kernel::MeshFromShape(avoid[i], 0.0);
        if (!solid || !mesh) {
            return Out::Failure("The bodies to avoid cannot be used");
        }
        include(solid.value.field->Low());
        include(solid.value.field->High());
        solid.value.index = i;
        plan.obstacles.push_back(std::move(solid.value));
        meshes.push_back(std::move(mesh.value));
    }
    const double around = 0.25 * Length(high - low) + 2.0 * plan.radius + spec.clearance;
    FreeSpace space(low - Vec3{around, around, around}, high + Vec3{around, around, around});
    for (const auto& face : faces) {
        const TopoDS_Shape& shape = kernel::OcctShape(face.body);
        const auto known = std::find_if(plan.bodies.begin(), plan.bodies.end(), [&](const Solid& body) { return body.shape.IsSame(shape); });
        plan.bodyOf.push_back(static_cast<std::size_t>(known - plan.bodies.begin()));
        if (known != plan.bodies.end()) {
            continue;
        }
        const auto mesh = kernel::MeshFromShape(face.body, 0.0);
        auto solid = MakeSolid(face.body);
        if (!mesh || !solid) {
            return Out::Failure(mesh ? solid.error : mesh.error);
        }
        space.Block(mesh.value, 0.9 * plan.radius);
        plan.bodies.push_back(std::move(solid.value));
    }
    for (const auto& t : terminals) {
        space.Open(t.center, t.center + t.out * (t.depth + plan.radius + 2.0 * space.Side()), std::max(plan.radius, 1.2 * space.Side()));
    }
    const FreeSpace withoutObstacles = space;
    for (const auto& mesh : meshes) { // A way through the middles of free cubes can be half a cube nearer.
        space.Block(mesh, spec.clearance + widest * plan.radius + 0.5 * space.Side());
    }
    /// True when the middle line of an arm keeps the distance to the bodies to avoid at a place. The cubes are
    /// too coarse to tell: they take straight lines for blocked that only come near.
    const double needed = spec.clearance + widest * plan.radius;
    const auto keepsAway = [&](const Vec3& p) {
        return std::none_of(plan.obstacles.begin(), plan.obstacles.end(), [&](const Solid& body) {
            return body.field->NearestTo(p, needed).distance < needed || body.field->Winding(p) > 0.5;
        });
    };
    const auto isClear = [&](const Vec3& from, const Vec3& to) {
        if (space.IsFree(from, to)) {
            return true;
        }
        if (!withoutObstacles.IsFree(from, to)) {
            return false;
        }
        const int steps = static_cast<int>(Length(to - from) / (0.25 * space.Side())) + 1;
        for (int i = 0; i <= steps; ++i) {
            if (!keepsAway(from + (to - from) * (static_cast<double>(i) / steps))) {
                return false;
            }
        }
        return true;
    };

    // Each arm first leaves its face straight, as far as there is room.
    std::vector<Vec3> starts;
    auto& lifts = plan.lifts;
    for (const auto& t : terminals) {
        double nearest = FreeSpace::kFar;
        for (const auto& other : terminals) {
            if (&other != &t) {
                nearest = std::min(nearest, Length(other.center - t.center));
            }
        }
        const double shortest = t.depth + plan.radius + space.Side();
        double lift = std::max(shortest, std::min(t.depth + 1.1 * t.reach, 0.38 * nearest));
        while (lift > shortest && !isClear(t.center + t.out * shortest, t.center + t.out * lift)) {
            lift = std::max(shortest, 0.8 * lift);
        }
        if (!isClear(t.center + t.out * lift, t.center + t.out * lift)) {
            return Out::Failure("There is no room in front of one of the faces. Enter a smaller distance or less material");
        }
        starts.push_back(t.center + t.out * lift);
        lifts.push_back(lift);
    }
    constexpr const char* kNoWay = "There is no way between the faces that keeps the distance. Enter a smaller distance or less material";

    /// Sets the plane in which the arms lie, as well as there is one, from the corners of their middle lines.
    const auto setPlane = [&](const std::vector<std::vector<Vec3>>& lines) {
        std::vector<Vec3> spread;
        for (const auto& t : terminals) {
            spread.push_back(t.center);
        }
        for (const auto& line : lines) {
            spread.insert(spread.end(), line.begin(), line.end());
        }
        plan.flat = ThinDirection(spread, terminals.front().xDir);
    };

    std::vector<FreeSpace::Ways> ways;
    for (const auto& s : starts) {
        ways.push_back(space.WaysFrom(s));
    }
    /// From the start of arm `a` to a place, around what is in the way, with as few corners as possible.
    const auto wayFrom = [&](std::size_t a, const Vec3& to) {
        if (isClear(starts[a], to)) {
            return std::vector<Vec3>{starts[a], to};
        }
        const auto all = Reversed(space.WayTo(ways[a], starts[a], to));
        std::vector<Vec3> line{all.front()};
        for (std::size_t from = 0; from + 1 < all.size();) {
            std::size_t next = all.size() - 1;
            while (next > from + 1 && !isClear(all[from], all[next])) {
                --next;
            }
            line.push_back(all[next]);
            from = next;
        }
        return line;
    };
    struct Bent {
        Course course;
        double startStraight = 0.0, endStraight = 0.0; // How far it runs straight at its ends
        double startBend = 1.0e100, endBend = 1.0e100; // The radius of the first and of the last bend
    };
    /// The line through the corners with as wide a bend at each as the lines to it allow. A foot keeps some
    /// of its straight line. Somewhat tighter bends serve where the wide ones would come too near to a body.
    const auto courseOf = [&](const std::vector<Vec3>& corners, const Terminal* from, const Terminal* to, double liftFrom, double liftTo) {
        const std::size_t last = corners.size() - 1;
        const auto length = [&](std::size_t i) { return Length(corners[i + 1] - corners[i]); };
        const auto kept = [&](const Terminal* t, double all) { return t ? t->depth + 0.35 * std::max(all - t->depth, 0.0) : 0.2 * all; };
        Bent bent;
        Course& course = bent.course;
        for (double bend = variant.bend;; bend *= 0.75) {
            std::vector<double> cuts(corners.size(), 0.0);
            for (std::size_t i = 1; i < last; ++i) {
                const double before = i == 1 ? length(0) - kept(from, length(0)) : 0.5 * length(i - 1);
                const double after = i + 1 == last ? length(i) - kept(to, length(i)) : 0.5 * length(i);
                cuts[i] = bend * std::max(0.0, std::min(before, after));
            }
            course = MakeCourse(corners, cuts);
            bool isFree = true;
            for (std::size_t i = 0; i < course.points.size(); ++i) {
                const double at = course.lengths[i];
                isFree = isFree && ((from && at < liftFrom) || (to && at > course.Total() - liftTo) || keepsAway(course.points[i]));
            }
            if (isFree || bend < 0.7 * variant.bend) {
                const auto radiusOf = [&](std::size_t i) {
                    const double angle = std::acos(std::clamp(Dot(Unit(corners[i] - corners[i - 1]), Unit(corners[i + 1] - corners[i])), -1.0, 1.0));
                    return angle < 1.0e-3 ? 1.0e100 : cuts[i] / std::tan(0.5 * angle);
                };
                if (last >= 2) {
                    bent.startStraight = length(0) - cuts[1];
                    bent.startBend = radiusOf(1);
                    bent.endStraight = length(last - 1) - cuts[last - 1];
                    bent.endBend = radiusOf(last - 1);
                } else {
                    bent.startStraight = bent.endStraight = length(0);
                }
                return bent;
            }
        }
    };
    const auto addArm = [&](std::vector<Vec3> corners, std::optional<std::size_t> from, std::optional<std::size_t> to) {
        if (!from && to) { // A foot comes first.
            std::reverse(corners.begin(), corners.end());
            std::swap(from, to);
        }
        Arm arm;
        arm.start = from ? &terminals[*from] : nullptr;
        arm.end = to ? &terminals[*to] : nullptr;
        arm.startRadius = from ? radiusAt(*from) : plan.radius;
        arm.endRadius = to ? radiusAt(*to) : plan.radius;
        arm.startLift = from ? lifts[*from] : 0.0;
        arm.endLift = to ? lifts[*to] : 0.0;
        auto bent = courseOf(corners, arm.start, arm.end, arm.startLift, arm.endLift);
        arm.course = std::move(bent.course);
        arm.startStraight = bent.startStraight;
        arm.endStraight = bent.endStraight;
        arm.startBend = bent.startBend;
        arm.endBend = bent.endBend;
        plan.arms.push_back(std::move(arm));
    };
    // What a hub has to hide of an arm
    double wide = plan.radius, distant = plan.radius;
    if (style == ConnectStyle::FlatArms) {
        wide = distant = std::hypot(0.62, 1.25) * plan.radius;
    } else if (style == ConnectStyle::Frame) {
        wide = distant = 0.7 * std::numbers::sqrt2 * plan.girderRadius;
    }
    /// Shortens the last line of some corners by `trim`, but leaves most of it.
    const auto trimmed = [](std::vector<Vec3> corners, double trim, double most) {
        const Vec3 &end = corners.back(), &before = corners[corners.size() - 2];
        const double length = Length(end - before);
        corners.back() = end - Unit(end - before) * std::min(trim, most * length);
        return corners;
    };

    if (count == 2) {
        std::vector<Vec3> corners = wayFrom(0, starts[1]);
        if (space.LengthTo(ways[0], starts[1]) == FreeSpace::kFar && !isClear(starts[0], starts[1])) {
            return Out::Failure(kNoWay);
        }
        corners.insert(corners.begin(), terminals[0].center);
        corners.push_back(terminals[1].center);
        setPlane({corners});
        addArm(std::move(corners), 0, 1);
        SetFlat(plan);
        return Out::Success(std::move(plan));
    }

    if (style == ConnectStyle::Chain) {
        // The shortest ways that reach all faces. A face with more than one way gets a hub in front of it.
        std::vector<std::pair<std::size_t, std::size_t>> links;
        std::set<std::size_t> reached{0};
        while (reached.size() < count) {
            double shortest = FreeSpace::kFar;
            std::pair<std::size_t, std::size_t> pair{};
            for (const auto i : reached) {
                for (std::size_t j = 0; j < count; ++j) {
                    if (!reached.contains(j) && space.LengthTo(ways[i], starts[j]) < shortest) {
                        shortest = space.LengthTo(ways[i], starts[j]);
                        pair = {i, j};
                    }
                }
            }
            if (shortest == FreeSpace::kFar) {
                return Out::Failure(kNoWay);
            }
            links.push_back(pair);
            reached.insert(pair.second);
        }
        std::vector<std::vector<Vec3>> lines;
        std::vector<std::vector<Vec3>> into(count); // The directions of the arms at each hub
        for (const auto& link : links) {
            lines.push_back(wayFrom(link.first, starts[link.second]));
            const auto& line = lines.back();
            into[link.first].push_back(Unit(line.front() - line[1]));
            into[link.second].push_back(Unit(line.back() - line[line.size() - 2]));
        }
        setPlane(lines);
        std::vector<double> trims(count, 0.0);
        std::vector<char> hasHub(count, 0);
        for (std::size_t i = 0; i < count; ++i) {
            if (into[i].size() < 2) {
                continue;
            }
            into[i].push_back(terminals[i].out);
            const HubSize size = SizeOfHub(into[i], wide, distant, variant.hub);
            hasHub[i] = 1;
            trims[i] = size.trim;
            plan.hubs.push_back({starts[i], size.radius, false});
            addArm(trimmed({terminals[i].center, starts[i]}, size.trim, 0.5 * (1.0 - terminals[i].depth / lifts[i])), i, std::nullopt);
        }
        for (std::size_t k = 0; k < links.size(); ++k) {
            const std::size_t a = links[k].first, b = links[k].second;
            auto line = lines[k];
            if (hasHub[b] != 0) {
                line = trimmed(std::move(line), trims[b], 0.4);
            } else {
                line.push_back(terminals[b].center);
            }
            std::reverse(line.begin(), line.end());
            if (hasHub[a] != 0) {
                line = trimmed(std::move(line), trims[a], 0.4);
            } else {
                line.push_back(terminals[a].center);
            }
            // The line now runs from `b` to `a`.
            addArm(std::move(line), hasHub[b] != 0 ? std::nullopt : std::optional<std::size_t>(b),
                   hasHub[a] != 0 ? std::nullopt : std::optional<std::size_t>(a));
        }
        SetFlat(plan);
        return Out::Success(std::move(plan));
    }

    // The place with the shortest arms. The exact one serves when it is free, as it keeps symmetry.
    Vec3 exact{};
    for (const auto& s : starts) {
        exact = exact + s * (1.0 / static_cast<double>(starts.size()));
    }
    for (int i = 0; i < 100; ++i) {
        Vec3 sum{};
        double weights = 0.0;
        for (const auto& s : starts) {
            const double weight = 1.0 / std::max(Length(s - exact), 1.0e-6);
            sum = sum + s * weight;
            weights += weight;
        }
        exact = sum * (1.0 / weights);
    }
    if (!std::all_of(starts.begin(), starts.end(), [&](const Vec3& s) { return isClear(s, exact); })) {
        const auto place = space.MeetingPlace(ways);
        if (place.empty()) {
            return Out::Failure(kNoWay);
        }
        exact = place.front();
    }
    std::vector<std::vector<Vec3>> lines;
    std::vector<Vec3> into;
    for (std::size_t i = 0; i < count; ++i) {
        auto line = wayFrom(i, exact);
        if (Length(exact - starts[i]) < 0.5 * plan.radius) { // The hub lies where this arm would bend. It stays straight.
            line = {terminals[i].center + terminals[i].out * Dot(exact - terminals[i].center, terminals[i].out)};
        }
        line.insert(line.begin(), terminals[i].center);
        into.push_back(Unit(line.back() - line[line.size() - 2]));
        lines.push_back(std::move(line));
    }
    setPlane(lines);
    bool isLevel = style == ConnectStyle::FlatArms;
    for (const auto& line : lines) {
        for (std::size_t i = 0; i + 1 < line.size(); ++i) {
            isLevel = isLevel && std::abs(Dot(Unit(line[i + 1] - line[i]), *plan.flat)) < 0.1;
        }
    }
    if (isLevel) { // Only the wide side counts between flat arms that lie in one plane.
        wide = distant = 1.25 * plan.radius;
    }
    const HubSize size = SizeOfHub(into, wide, distant, variant.hub);
    plan.hubs.push_back({exact, size.radius, isLevel});
    for (std::size_t i = 0; i < count; ++i) {
        const bool isShort = lines[i].size() == 2;
        addArm(trimmed(std::move(lines[i]), size.trim, isShort ? 0.5 * (1.0 - terminals[i].depth / std::max(lifts[i], 1.0e-9)) : 0.6), i, std::nullopt);
    }
    SetFlat(plan);
    return Out::Success(std::move(plan));
}

} // namespace spark3d::connect::connecting
