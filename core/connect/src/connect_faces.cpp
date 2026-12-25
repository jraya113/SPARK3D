#include "spark3d/connect/connect_faces.hpp"

#include "arms.hpp"
#include "convex_hull.hpp"
#include "course.hpp"
#include "free_space.hpp"
#include "lattice.hpp"
#include "terminals.hpp"

#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/library_faults.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/kernel/occt_shape.hpp"
#include "spark3d/meshedit/distance_field.hpp"

#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepFilletAPI_MakeFillet.hxx>
#include <BRepGProp.hxx>
#include <BRepOffsetAPI_MakeOffsetShape.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepPrimAPI_MakeSphere.hxx>
#include <GProp_GProps.hxx>
#include <GeomAPI_Interpolate.hxx>
#include <Geom_BSplineCurve.hxx>
#include <NCollection_HArray1.hxx>
#include <NCollection_IndexedMap.hxx>
#include <NCollection_List.hxx>
#include <ShapeFix_Shape.hxx>
#include <Standard_Failure.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Solid.hxx>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <numbers>
#include <optional>
#include <set>
#include <string>
#include <utility>

namespace spark3d::connect {
namespace {

using kernel::Result;
using kernel::Shape;
constexpr double kPi = std::numbers::pi;
constexpr const char* kFailed = "This shape cannot be made between these faces. Try another one, or another amount of material";

gp_Pnt ToPoint(const Vec3& p) { return {p.x, p.y, p.z}; }
gp_Vec ToVector(const Vec3& p) { return {p.x, p.y, p.z}; }
gp_Dir ToDirection(const Vec3& p) { return {p.x, p.y, p.z}; }

double VolumeOf(const TopoDS_Shape& shape) {
    GProp_GProps properties;
    BRepGProp::VolumeProperties(shape, properties);
    return properties.Mass();
}

using Shapes = NCollection_List<TopoDS_Shape>;

struct Fused {
    TopoDS_Shape shape;
    std::vector<TopoDS_Edge> seams; // Where the parts meet
};
/// `loose` is the distance below which two parts count as touching, or 0 for the usual one.
Fused Join(const std::vector<TopoDS_Shape>& parts, double loose) {
    if (parts.empty() || std::any_of(parts.begin(), parts.end(), [](const TopoDS_Shape& part) { return part.IsNull(); })) {
        return {};
    }
    if (parts.size() == 1) {
        return {parts.front(), {}};
    }
    Shapes first;
    Shapes others;
    first.Append(parts.front());
    for (std::size_t i = 1; i < parts.size(); ++i) {
        others.Append(parts[i]);
    }
    BRepAlgoAPI_Fuse fuse;
    fuse.SetArguments(first);
    fuse.SetTools(others);
    fuse.SetRunParallel(false);
    if (loose > 0.0) {
        fuse.SetFuzzyValue(loose);
    }
    fuse.Build();
    if (!fuse.IsDone() || fuse.HasErrors()) {
        return {};
    }
    Fused out{fuse.Shape(), {}};
    NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher> kept;
    TopExp::MapShapes(out.shape, TopAbs_EDGE, kept);
    for (const auto& edge : fuse.SectionEdges()) {
        if (kept.Contains(edge)) { // Some of them end up inside of the body and are gone.
            out.seams.push_back(TopoDS::Edge(edge));
        }
    }
    return out;
}

TopoDS_Shape CutAway(const TopoDS_Shape& shape, const std::vector<TopoDS_Shape>& tools) {
    if (tools.empty()) {
        return shape;
    }
    Shapes first;
    Shapes others;
    first.Append(shape);
    for (const auto& tool : tools) {
        others.Append(tool);
    }
    BRepAlgoAPI_Cut cut;
    cut.SetArguments(first);
    cut.SetTools(others);
    cut.SetRunParallel(false);
    cut.Build();
    return cut.IsDone() && !cut.HasErrors() ? cut.Shape() : TopoDS_Shape();
}

TopoDS_Wire SmoothRing(const std::vector<Vec3>& points) {
    const occ::handle<NCollection_HArray1<gp_Pnt>> all = new NCollection_HArray1<gp_Pnt>(1, static_cast<int>(points.size()));
    for (std::size_t i = 0; i < points.size(); ++i) {
        all->SetValue(static_cast<int>(i) + 1, ToPoint(points[i]));
    }
    GeomAPI_Interpolate curve(all, true, 1.0e-7);
    curve.Perform();
    return BRepBuilderAPI_MakeWire(BRepBuilderAPI_MakeEdge(curve.Curve()).Edge()).Wire();
}

/// Leaves out the points that lie on the line between their neighbours.
TopoDS_Wire SharpRing(const std::vector<Vec3>& points) {
    BRepBuilderAPI_MakePolygon ring;
    for (std::size_t i = 0; i < points.size(); ++i) {
        const Vec3 &before = points[(i + points.size() - 1) % points.size()], &after = points[(i + 1) % points.size()];
        if (Length(Cross(points[i] - before, after - points[i])) > 1.0e-9 * Length(after - before) * Length(after - before)) {
            ring.Add(ToPoint(points[i]));
        }
    }
    ring.Close();
    return ring.Wire();
}

/// Rounds the corners where arms meet, if the geometry allows it.
TopoDS_Shape Rounded(const Fused& joined, double radius) {
    for (const double part : {1.0, 0.5}) {
        try {
            BRepFilletAPI_MakeFillet fillet(joined.shape);
            for (const auto& edge : joined.seams) {
                fillet.Add(radius * part, edge);
            }
            kernel::GuardLibrary([&fillet] { fillet.Build(); });
            if (fillet.IsDone() && BRepCheck_Analyzer(fillet.Shape()).IsValid() && VolumeOf(fillet.Shape()) > VolumeOf(joined.shape)) {
                return fillet.Shape();
            }
        } catch (const Standard_Failure&) {
            continue; // It stays as it is.
        }
    }
    return joined.shape;
}

// --- The plan ---

/// A body as triangles, to find out quickly what is inside of it or near it.
struct Solid {
    TopoDS_Shape shape;
    std::shared_ptr<const meshedit::DistanceField> field;
    std::vector<Vec3> points; // Some of the corners of the triangles
    double chord = 0.0;       // How far the triangles can be from the body
    std::size_t index = 0;    // In the list of bodies to avoid
};

Result<Solid> MakeSolid(const Shape& body) {
    using Out = Result<Solid>;
    auto mesh = kernel::MeshFromShape(body, 0.0);
    if (!mesh || mesh.value.points.empty()) {
        return Out::Failure(mesh ? "One of the bodies is empty" : mesh.error);
    }
    Solid solid;
    solid.shape = kernel::OcctShape(body);
    for (std::size_t i = 0; i < mesh.value.points.size(); i += mesh.value.points.size() / 400 + 1) {
        solid.points.push_back(mesh.value.points[i]);
    }
    solid.field = std::make_shared<const meshedit::DistanceField>(mesh.value);
    solid.chord = (kernel::IsMesh(body) ? 1.0e-6 : 5.0e-4) * Length(solid.field->High() - solid.field->Low());
    return Out::Success(std::move(solid));
}

/// Where arms meet: a ball, or a disc between flat arms.
struct Hub {
    Vec3 at{};
    double radius = 1.0;
    bool isDisc = false;
};

/// What the fallbacks change when the first try gives no sound solid.
struct Variant {
    double hub = 1.0;  // Makes the hubs larger
    double bend = 1.0; // Makes the bends tighter
    bool isRounded = true;
    double loose = 0.0; // See Join
};

struct Plan {
    std::vector<Terminal> terminals;
    std::vector<double> lifts;  // How far each arm runs straight from its face
    std::vector<double> sinks;  // How deep each foot starts within its body
    std::vector<std::size_t> bodyOf; // Of each terminal, in `bodies`
    std::vector<Solid> bodies;
    std::vector<Solid> obstacles;
    std::vector<Arm> arms;
    std::vector<Hub> hubs;
    double radius = 1.0;
    double rodRadius = 1.0;
    double girderRadius = 1.0; // Of a girder at a hub
    mutable std::vector<TopoDS_Shape> girders; // Kept, as they take longest to make and stay when feet change
    bool isTight = false;      // With bodies in the way
    std::optional<Vec3> flat;  // Across the plane in which the arms lie, as well as there is one
};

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

// --- The styles ---

std::vector<TopoDS_Shape> ArmsOf(const Plan& plan, Section section) {
    std::vector<TopoDS_Shape> parts;
    for (auto arm : plan.arms) {
        const auto index = [&](const Terminal* t) { return static_cast<std::size_t>(t - plan.terminals.data()); };
        arm.startSink = arm.start ? plan.sinks[index(arm.start)] : 0.0;
        arm.endSink = arm.end ? plan.sinks[index(arm.end)] : 0.0;
        parts.push_back(SolidArm(arm, section));
    }
    for (const auto& hub : plan.hubs) {
        if (hub.isDisc) { // A little thicker than the arms, so that no faces lie in each other.
            const double thick = 0.85 * plan.radius;
            const gp_Ax2 axes(ToPoint(hub.at - *plan.flat * thick), ToDirection(*plan.flat));
            parts.push_back(BRepPrimAPI_MakeCylinder(axes, hub.radius, 2.0 * thick).Shape());
        } else {
            parts.push_back(BRepPrimAPI_MakeSphere(ToPoint(hub.at), hub.radius).Shape());
        }
    }
    return parts;
}

/// The corners of the feet, a little within their bodies where these are cut away afterwards.
std::vector<Vec3> FootPoints(const Plan& plan) {
    std::vector<Vec3> points;
    for (std::size_t i = 0; i < plan.terminals.size(); ++i) {
        const auto& t = plan.terminals[i];
        const auto add = [&](const Vec3& p) { points.push_back(p - t.out * plan.sinks[i]); };
        std::for_each(t.outline.begin(), t.outline.end(), add);
        std::for_each(t.corners.begin(), t.corners.end(), add);
        std::for_each(t.sharp.begin(), t.sharp.end(), add);
    }
    return points;
}

/// A plate in the plane of the arms, from foot to foot. Null with a reason when there is no such plane.
TopoDS_Shape PlateOf(const Plan& plan, std::string& error) {
    const Vec3 n = *plan.flat, x = AnyAcross(n), y = Cross(n, x);
    std::vector<Vec3> line;
    Vec3 origin{};
    for (const auto& arm : plan.arms) {
        line.insert(line.end(), arm.course.points.begin(), arm.course.points.end());
    }
    for (const auto& p : line) {
        origin = origin + p * (1.0 / static_cast<double>(line.size()));
    }
    for (const auto& p : line) {
        if (std::abs(Dot(p - origin, n)) > 0.7 * plan.radius) {
            error = "A plate fits only between faces whose arms lie about in one plane. Try another shape";
            return {};
        }
    }
    const double half = 0.3 * plan.radius;
    std::vector<Vec2> points;
    const auto add = [&](const Vec3& p) { points.push_back({Dot(p - origin, x), Dot(p - origin, y)}); };
    std::for_each(line.begin(), line.end(), add);
    // The plate ends within each arm, a little above its foot and a little narrower.
    std::vector<double> heights;
    for (std::size_t i = 0; i < plan.terminals.size(); ++i) {
        const auto& t = plan.terminals[i];
        const double height = (t.depth > 0.0 ? 0.3 * t.depth : 0.05 * plan.lifts[i]) + half * std::abs(Dot(n, t.out));
        heights.push_back(height);
        if (std::abs(Dot(n, t.out)) < 0.7) {
            for (const auto& p : t.outline) {
                add(t.center + (p - t.center) * 0.8 + t.out * (1.001 * height));
            }
        }
    }
    auto outline = ConvexOutline(std::move(points));
    for (std::size_t i = 0; i < plan.terminals.size(); ++i) {
        const auto& t = plan.terminals[i];
        const auto above = [&](const Vec2& p) { return Dot(origin + x * p.u + y * p.v - t.center, t.out) - heights[i]; };
        std::vector<Vec2> kept;
        for (std::size_t k = 0; k < outline.size(); ++k) {
            const Vec2 &a = outline[k], &b = outline[(k + 1) % outline.size()];
            const double ha = above(a), hb = above(b);
            if (ha >= 0.0) {
                kept.push_back(a);
            }
            if ((ha >= 0.0) != (hb >= 0.0)) {
                const double part = ha / (ha - hb);
                kept.push_back({a.u + (b.u - a.u) * part, a.v + (b.v - a.v) * part});
            }
        }
        outline = std::move(kept);
    }
    double area = 0.0;
    for (std::size_t k = 0; k < outline.size(); ++k) {
        const Vec2 &a = outline[k], &b = outline[(k + 1) % outline.size()];
        area += 0.5 * (a.u * b.v - a.v * b.u);
    }
    if (outline.size() < 3 || area < plan.radius * plan.radius) {
        error = "There is no room for a plate between these faces. Try another shape";
        return {};
    }
    std::vector<Vec3> ring;
    for (const auto& p : outline) {
        ring.push_back(origin + x * p.u + y * p.v - n * half);
    }
    return BRepPrimAPI_MakePrism(BRepBuilderAPI_MakeFace(SharpRing(ring), true).Face(), ToVector(n * (2.0 * half))).Shape();
}

/// Lattice girders along the arms. Each stands on a plate that covers the face, and ends within it. With
/// other bodies in the way, a girder is only as wide as an arm would be.
std::vector<TopoDS_Shape> GirdersOf(const Plan& plan) {
    std::vector<TopoDS_Shape> parts;
    const double bar = 0.9 * plan.rodRadius, thick = 1.1 * plan.rodRadius, plate = 1.6 * plan.rodRadius;
    std::vector<const Terminal*> plated;
    const auto stand = [&](const Terminal* t) {
        if (std::find(plated.begin(), plated.end(), t) != plated.end()) {
            return;
        }
        plated.push_back(t);
        const double sink = plan.sinks[static_cast<std::size_t>(t - plan.terminals.data())];
        std::vector<Vec3> ring;
        for (const auto& p : t->border) {
            ring.push_back(p - t->out * sink);
        }
        const TopoDS_Wire wire = t->sharp.empty() && t->border.size() > 8 ? SmoothRing(ring) : SharpRing(ring);
        parts.push_back(BRepPrimAPI_MakePrism(BRepBuilderAPI_MakeFace(wire, true).Face(), ToVector(t->out * (t->depth + plate + sink))).Shape());
    };
    for (const auto& arm : plan.arms) {
        stand(arm.start);
        if (arm.end) {
            stand(arm.end);
        }
        if (plan.girders.size() == plan.arms.size()) {
            continue;
        }
        Arm girder = arm;
        if (!plan.isTight) {
            girder.startRadius = std::max(arm.startRadius, 0.6 * arm.start->reach);
            girder.endRadius = arm.end ? std::max(arm.endRadius, 0.6 * arm.end->reach) : plan.girderRadius;
        }
        const double total = arm.course.Total();
        const double from = arm.start->depth + 0.5 * plate, to = total - (arm.end ? arm.end->depth + 0.5 * plate : 0.0);
        if (to - from < 4.0 * bar) {
            plan.girders.clear();
            return {};
        }
        // The bays are about as long as the girder is wide there, so that the bars meet at wide angles.
        constexpr int kSteps = 64;
        std::vector<double> places;
        for (int i = 0; i <= kSteps; ++i) {
            places.push_back(from + (to - from) * i / kSteps);
        }
        const double inset = 1.2 * thick;
        const auto fine = StationsOf(girder, Section::Square, places, inset);
        std::vector<double> bays{0.0};
        for (std::size_t i = 0; i < kSteps; ++i) {
            const double side = 0.5 * (Length(fine.rings[i][1] - fine.rings[i][0]) + Length(fine.rings[i + 1][1] - fine.rings[i + 1][0]));
            bays.push_back(bays.back() + (places[i + 1] - places[i]) / std::max(side, 4.0 * bar));
        }
        const int count = std::clamp(static_cast<int>(std::lround(bays.back())), 1, 12);
        std::vector<double> chosen;
        for (int k = 0; k <= count; ++k) {
            const double wanted = bays.back() * k / count;
            const auto next = std::upper_bound(bays.begin() + 1, bays.end() - 1, wanted);
            const auto i = static_cast<std::size_t>(next - bays.begin());
            chosen.push_back(places[i - 1] + (places[i] - places[i - 1]) * std::clamp((wanted - bays[i - 1]) / std::max(bays[i] - bays[i - 1], 1.0e-12), 0.0, 1.0));
        }
        plan.girders.push_back(LatticeTube(StationsOf(girder, Section::Square, chosen, inset), bar, thick));
    }
    parts.insert(parts.end(), plan.girders.begin(), plan.girders.end());
    for (const auto& hub : plan.hubs) {
        parts.push_back(BRepPrimAPI_MakeSphere(ToPoint(hub.at), hub.radius).Shape());
    }
    return parts;
}

/// The parts of the shape before they are joined and the bodies are cut away. Empty when it cannot be made,
/// with a reason if there is a special one.
std::vector<TopoDS_Shape> PartsOf(const Plan& plan, ConnectStyle style, std::string& error) {
    std::vector<TopoDS_Shape> parts;
    switch (style) {
    case ConnectStyle::SmoothArms:
    case ConnectStyle::Chain: parts = ArmsOf(plan, Section::Round); break;
    case ConnectStyle::FlatArms: parts = ArmsOf(plan, Section::Flat); break;
    case ConnectStyle::Web:
        parts = ArmsOf(plan, Section::Round);
        parts.push_back(PlateOf(plan, error));
        break;
    case ConnectStyle::Block: {
        const auto hull = ConvexHull(FootPoints(plan));
        const auto solid = hull.corners.empty() ? Result<Shape>::Failure(kFailed) : kernel::SolidFromMesh(hull);
        parts.push_back(solid ? kernel::OcctShape(solid.value) : TopoDS_Shape());
        break;
    }
    case ConnectStyle::Frame: parts = GirdersOf(plan); break;
    }
    if (parts.empty() || std::any_of(parts.begin(), parts.end(), [](const TopoDS_Shape& part) { return part.IsNull(); })) {
        return {};
    }
    return parts;
}

TopoDS_Shape Joined(const std::vector<TopoDS_Shape>& parts, const Plan& plan, ConnectStyle style, const Variant& variant) {
    const auto joined = Join(parts, variant.loose);
    const bool isRound = style == ConnectStyle::SmoothArms || style == ConnectStyle::Chain;
    return isRound && variant.isRounded && !joined.seams.empty() ? Rounded(joined, 0.45 * plan.radius) : joined.shape;
}

// --- Room for the other bodies ---

/// The body with `distance` around it.
TopoDS_Shape Grown(const Shape& body, double distance) {
    const TopoDS_Shape shape = BRepBuilderAPI_Copy(kernel::OcctShape(body), true, false).Shape();
    if (distance <= 1.0e-6 && !kernel::IsMesh(body)) {
        return shape;
    }
    if (!kernel::IsMesh(body)) {
        try {
            BRepOffsetAPI_MakeOffsetShape offset;
            kernel::GuardLibrary([&] {
                offset.PerformByJoin(shape, distance, 1.0e-3, BRepOffset_Skin, false, false, GeomAbs_Arc);
            });
            if (offset.IsDone() && !offset.Shape().IsNull() && TopExp_Explorer(offset.Shape(), TopAbs_SOLID).More() &&
                BRepCheck_Analyzer(offset.Shape()).IsValid() && VolumeOf(offset.Shape()) > VolumeOf(shape)) {
                return offset.Shape();
            }
        } catch (const Standard_Failure&) {
            // The box below serves instead.
        }
    }
    const auto box = kernel::KernelAdapter::ComputeBoundingBox(body);
    if (!box) {
        return {};
    }
    const auto& b = box.value;
    const Vec3 corner = b.min - Vec3{distance, distance, distance};
    const auto made = kernel::KernelAdapter::MakeBox(b.SizeX() + 2.0 * distance, b.SizeY() + 2.0 * distance, b.SizeZ() + 2.0 * distance, corner);
    return made ? kernel::OcctShape(made.value) : TopoDS_Shape();
}

/// Points all over the surface of a shape, no farther apart than about a fiftieth of its size.
struct Samples {
    std::vector<Vec3> points;
    double chord = 0.0; // How far they can be from the shape
    std::shared_ptr<const meshedit::DistanceField> field; // Of the shape, to see what lies within it
    std::vector<const Terminal*> round; // The feet in round parts
};
kernel::Triangles TrianglesOf(const TopoDS_Shape& shape) {
    const auto mesh = kernel::MeshFromShape(kernel::FromOcctShape(shape), 0.0);
    return mesh ? mesh.value : kernel::Triangles{};
}
void AddSamples(Samples& out, const kernel::Triangles& mesh) {
    if (mesh.points.empty()) {
        return;
    }
    Vec3 low = mesh.points.front(), high = low;
    for (const auto& p : mesh.points) {
        low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
        high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
    }
    out.chord = std::max(out.chord, 5.0e-4 * Length(high - low));
    const double step = 0.03 * Length(high - low);
    out.points.insert(out.points.end(), mesh.points.begin(), mesh.points.end());
    for (const auto& corners : mesh.corners) {
        const Vec3 &a = mesh.points[corners[0]], &b = mesh.points[corners[1]], &c = mesh.points[corners[2]];
        const int parts = std::min(12, static_cast<int>(std::max({Length(b - a), Length(c - b), Length(a - c)}) / step) + 1);
        for (int i = 0; i <= parts; ++i) {
            for (int j = 0; i + j <= parts; ++j) {
                if (parts > 1 && (i % parts != 0 || j % parts != 0)) {
                    out.points.push_back(a + (b - a) * (static_cast<double>(i) / parts) + (c - a) * (static_cast<double>(j) / parts));
                }
            }
        }
    }
}

/// The points on the parts of a shape, without those within the round parts that the feet start in. These
/// are cut away in any case.
/// Within a round part that a foot starts in
bool IsHidden(const Vec3& p, const std::vector<const Terminal*>& round, double spare) {
    return std::any_of(round.begin(), round.end(), [&](const Terminal* t) {
        const Vec3 from = p - t->center;
        return std::abs(Dot(from, t->xDir)) < 0.5 * t->height + spare && Length(Across(from, t->xDir)) < t->depth + spare;
    });
}

Samples SamplesOf(const std::vector<TopoDS_Shape>& parts, const Plan& plan) {
    Samples all;
    kernel::Triangles whole;
    for (const auto& part : parts) {
        const auto mesh = TrianglesOf(part);
        AddSamples(all, mesh);
        const auto first = static_cast<std::uint32_t>(whole.points.size());
        whole.points.insert(whole.points.end(), mesh.points.begin(), mesh.points.end());
        for (const auto& corners : mesh.corners) {
            whole.corners.push_back({corners[0] + first, corners[1] + first, corners[2] + first});
        }
    }
    Samples out;
    out.chord = all.chord;
    out.field = std::make_shared<const meshedit::DistanceField>(whole);
    for (const auto& t : plan.terminals) {
        if (t.depth > 0.0) {
            out.round.push_back(&t);
        }
    }
    for (const auto& p : all.points) {
        if (!IsHidden(p, out.round, all.chord)) {
            out.points.push_back(p);
        }
    }
    return out;
}

/// True when the shape comes nearer to a body than `distance`, or with 0 when it takes space from it.
/// A touch counts as none, up to the distance that the triangles can be wrong by.
bool Reaches(const Samples& samples, const Solid& body, double distance) {
    const Vec3 &low = body.field->Low(), &high = body.field->High();
    const double spare = samples.chord + body.chord;
    for (const auto& p : samples.points) {
        if (p.x < low.x - distance || p.y < low.y - distance || p.z < low.z - distance || p.x > high.x + distance || p.y > high.y + distance ||
            p.z > high.z + distance) {
            continue;
        }
        if (distance > 0.0 && body.field->NearestTo(p, distance).distance < distance - spare) {
            return true;
        }
        if (body.field->NearestTo(p, 2.0 * spare).distance > spare && body.field->Winding(p) > 0.5) {
            return true;
        }
    }
    // A body can also lie within the shape, where no point of the shape is.
    for (const auto& p : body.points) {
        if (!IsHidden(p, samples.round, spare) && samples.field->NearestTo(p, 2.0 * spare + distance).distance > spare + distance && samples.field->Winding(p) > 0.5) {
            return true;
        }
    }
    return false;
}

TopoDS_Shape LargestSolid(const TopoDS_Shape& shape) {
    TopoDS_Shape largest;
    double most = 0.0;
    for (TopExp_Explorer it(shape, TopAbs_SOLID); !shape.IsNull() && it.More(); it.Next()) {
        if (const double volume = VolumeOf(it.Current()); volume > most) {
            most = volume;
            largest = it.Current();
        }
    }
    return largest;
}

/// The bodies that have to be cut away from the parts when these are joined: a body with a round part that a
/// foot starts in always, as the foot starts on its axis, and each other one that the parts run into. A foot on a
/// flat face only touches its body, and cutting there would do harm. When such a body has to be cut away all the
/// same, its feet have to start within it: `toSink` gets those that do not yet.
struct Tools {
    std::vector<TopoDS_Shape> shapes;
    bool hasObstacles = false;
    bool isSound = true;
};
Tools ToolsFor(const std::vector<TopoDS_Shape>& parts, const Plan& plan, const std::vector<Shape>& avoid, double clearance, std::vector<std::size_t>& toSink) {
    Tools tools;
    for (const auto& t : plan.terminals) { // A round part keeps its place and its bore.
        if (t.depth > 0.0) {
            const gp_Ax2 axes(ToPoint(t.center - t.xDir * (0.5 * t.height)), ToDirection(t.xDir));
            tools.shapes.push_back(BRepPrimAPI_MakeCylinder(axes, t.depth, t.height).Shape());
        }
    }
    const Samples samples = SamplesOf(parts, plan);
    for (std::size_t b = 0; b < plan.bodies.size(); ++b) {
        if (!Reaches(samples, plan.bodies[b], 0.0)) {
            continue;
        }
        for (std::size_t i = 0; i < plan.terminals.size(); ++i) {
            if (plan.bodyOf[i] == b && plan.terminals[i].depth == 0.0 && plan.sinks[i] == 0.0) {
                toSink.push_back(i);
            }
        }
        tools.shapes.push_back(BRepBuilderAPI_Copy(plan.bodies[b].shape, true, false).Shape());
    }
    for (const auto& body : plan.obstacles) {
        if (Reaches(samples, body, clearance)) {
            const auto grown = Grown(avoid[body.index], clearance);
            tools.isSound = tools.isSound && !grown.IsNull();
            tools.shapes.push_back(grown);
            tools.hasObstacles = true;
        }
    }
    return tools;
}

/// What is left of the shape when the bodies have their room.
Result<Shape> Trimmed(const TopoDS_Shape& shape, const Tools& tools, const std::vector<FaceToConnect>& faces) {
    using Out = Result<Shape>;
    TopoDS_Shape largest = LargestSolid(CutAway(shape, tools.shapes));
    if (!largest.IsNull() && !BRepCheck_Analyzer(largest).IsValid()) { // Small faults can often be mended.
        ShapeFix_Shape fix(largest);
        fix.Perform();
        largest = LargestSolid(fix.Shape());
    }
    if (largest.IsNull() || !BRepCheck_Analyzer(largest).IsValid() || VolumeOf(largest) <= 0.0) {
        return Out::Failure(kFailed);
    }
    for (const auto& face : faces) {
        const auto of = kernel::KernelAdapter::GetFaceSubShape(face.body, face.face);
        const BRepExtrema_DistShapeShape distance(largest, kernel::OcctShape(of.value));
        if (!distance.IsDone() || distance.Value() > 1.0e-3) {
            return Out::Failure(tools.hasObstacles ? "The bodies in the way cut this shape apart. Try another one, or a smaller distance" : kFailed);
        }
    }
    return Out::Success(kernel::FromOcctShape(largest));
}

} // namespace

Result<Shape> ConnectFaces(const std::vector<FaceToConnect>& faces, const std::vector<Shape>& avoid, const ConnectSpec& spec) {
    using Out = Result<Shape>;
    if (faces.size() < 2) {
        return Out::Failure("Select two or more faces");
    }
    constexpr std::size_t kMostFaces = 100; // Each one takes some MB while the ways are looked for.
    if (faces.size() > kMostFaces) {
        return Out::Failure("Select at most " + std::to_string(kMostFaces) + " faces");
    }
    if (!(spec.clearance >= 0.0 && spec.clearance <= 1.0e6)) {
        return Out::Failure("Enter a distance from 0 to 1000 m");
    }
    // The first proportions look best. The others serve when these give no sound solid.
    constexpr std::size_t kVariants = 4;
    const Variant variants[kVariants] = {{1.0, 1.0, true, 0.0}, {1.12, 1.0, false, 0.0}, {1.0, 0.6, false, 0.0}, {1.25, 0.8, false, 1.0e-5}};
    std::string error = kFailed;
    for (std::size_t tried = 0; tried < kVariants; ++tried) {
        const Variant& variant = variants[tried];
        try {
            auto made = MakePlan(faces, avoid, spec, variant);
            if (!made) {
                return Out::Failure(made.error);
            }
            Plan& plan = made.value;
            std::string reason;
            auto parts = PartsOf(plan, spec.style, reason);
            if (!reason.empty()) {
                return Out::Failure(reason);
            }
            if (parts.empty()) {
                continue;
            }
            std::vector<std::size_t> toSink;
            Tools tools = ToolsFor(parts, plan, avoid, spec.clearance, toSink);
            if (!toSink.empty()) {
                for (const auto i : toSink) { // Deep enough for a clean cut, and less than any wall is thick
                    plan.sinks[i] = 0.03 * plan.terminals[i].reach;
                }
                parts = PartsOf(plan, spec.style, reason); // The same bodies are cut away from these.
                if (parts.empty()) {
                    continue;
                }
            }
            if (!tools.isSound) {
                return Out::Failure("The bodies to avoid cannot be used");
            }
            const TopoDS_Shape shape = Joined(parts, plan, spec.style, variant);
            if (shape.IsNull()) {
                continue;
            }
            auto trimmed = Trimmed(shape, tools, faces);
            if (trimmed) {
                return trimmed;
            }
            error = trimmed.error;
            if (error != kFailed) { // Cut apart by a body: only the last proportions differ enough to help.
                tried = std::max(tried, kVariants - 2);
            }
        } catch (const Standard_Failure&) {
            continue;
        }
    }
    return Out::Failure(error);
}

} // namespace spark3d::connect
