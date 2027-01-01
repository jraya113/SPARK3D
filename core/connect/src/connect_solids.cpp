#include "connect_parts.hpp"
#include "convex_hull.hpp"
#include "course.hpp"
#include "free_space.hpp"
#include "lattice.hpp"
#include "spark3d/kernel/library_faults.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/kernel/occt_shape.hpp"

#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepFilletAPI_MakeFillet.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepPrimAPI_MakeSphere.hxx>
#include <GeomAPI_Interpolate.hxx>
#include <Geom_BSplineCurve.hxx>
#include <NCollection_HArray1.hxx>
#include <Standard_Failure.hxx>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <memory>
#include <string>
#include <utility>
#include <vector>

// The arms, plates and girders.
namespace spark3d::connect::connecting {

namespace {

gp_Vec ToVector(const Vec3& p) { return {p.x, p.y, p.z}; }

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

} // namespace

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

} // namespace spark3d::connect::connecting
