#include "flat_regions.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRep_Builder.hxx>
#include <Geom_Circle.hxx>
#include <Geom_Curve.hxx>
#include <TopAbs_Orientation.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Vertex.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Ax2.hxx>
#include <gp_Circ.hxx>
#include <gp_Pln.hxx>
#include <gp_Pnt.hxx>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace spark3d::kernel::detail {

namespace {

constexpr double kSame = 2.0e-6;  // Points closer than this are one
constexpr double kSlack = 1.0e-5; // For distances from the outlines
constexpr double kTurn = 2.0 * std::numbers::pi;

gp_XY Direction(double angle) {
    return {std::cos(angle), std::sin(angle)};
}

double AngleOf(const gp_XY& direction) {
    return std::atan2(direction.Y(), direction.X());
}

/// The curve moved to its left. Nothing is left of an arc that is bent more tightly.
std::optional<FlatCurve> MovedLeft(const FlatCurve& curve, double distance) {
    FlatCurve out = curve;
    if (curve.radius <= 0.0) {
        const gp_XY along = curve.Along(0.0);
        const gp_XY left(-along.Y() * distance, along.X() * distance);
        out.start += left;
        out.end += left;
        return out;
    }
    out.radius += curve.turn > 0.0 ? -distance : distance;
    if (out.radius <= kSame) {
        return std::nullopt;
    }
    out.start = curve.centre + (curve.start - curve.centre) * (out.radius / curve.radius);
    out.end = curve.centre + (curve.end - curve.centre) * (out.radius / curve.radius);
    return out;
}

/// Places where the whole lines or circles of two curves meet.
std::vector<gp_XY> Crossings(const FlatCurve& a, const FlatCurve& b) {
    if (a.radius <= 0.0 && b.radius <= 0.0) {
        const gp_XY u = a.end - a.start;
        const gp_XY v = b.end - b.start;
        const double area = u.Crossed(v);
        if (std::abs(area) < 1.0e-12 * u.Modulus() * v.Modulus()) {
            return {};
        }
        return {a.start + u * ((b.start - a.start).Crossed(v) / area)};
    }
    gp_XY foot;
    gp_XY across;
    double radius = 0.0;
    if (a.radius > 0.0 && b.radius > 0.0) {
        const gp_XY between = b.centre - a.centre;
        const double apart = between.Modulus();
        if (apart < kSame) {
            return {};
        }
        const double along = (apart * apart + a.radius * a.radius - b.radius * b.radius) / (2.0 * apart);
        foot = a.centre + between * (along / apart);
        across = gp_XY(-between.Y(), between.X()) / apart;
        radius = a.radius * a.radius - along * along;
    } else {
        const FlatCurve& line = a.radius > 0.0 ? b : a;
        const FlatCurve& arc = a.radius > 0.0 ? a : b;
        across = line.Along(0.0);
        foot = line.start + across * (arc.centre - line.start).Dot(across);
        radius = arc.radius * arc.radius - (foot - arc.centre).SquareModulus();
    }
    // Curves that just touch may miss each other by a rounding error.
    if (radius < -kSame * std::max(a.radius, b.radius)) {
        return {};
    }
    const double half = std::sqrt(std::max(0.0, radius));
    return {foot + across * half, foot - across * half};
}

double WindingAngle(const Outlines& outlines, const gp_XY& point) {
    double sum = 0.0;
    for (const FlatCurve& curve : outlines) {
        const int steps = curve.radius > 0.0 ? static_cast<int>(std::ceil(std::abs(curve.turn) / 0.05)) : 1;
        gp_XY from = curve.start - point;
        for (int i = 1; i <= steps; ++i) {
            const gp_XY to = curve.At(static_cast<double>(i) / steps) - point;
            sum += std::atan2(from.Crossed(to), from.Dot(to));
            from = to;
        }
    }
    return sum;
}

bool IsDeepIn(const Outlines& area, const gp_XY& point, double distance) {
    bool isOnOpen = false;
    for (const FlatCurve& curve : area) {
        const double free = curve.DistanceTo(point);
        if (!curve.isOpen && free < distance - kSlack) {
            return false;
        }
        isOnOpen = isOnOpen || (curve.isOpen && free < kSlack);
    }
    return isOnOpen || WindingAngle(area, point) > std::numbers::pi;
}

/// All lines and arcs on which the inner area can end.
std::vector<FlatCurve> Limits(const Outlines& area, double distance) {
    std::vector<FlatCurve> out;
    for (const FlatCurve& curve : area) {
        if (curve.isOpen) {
            out.push_back(curve);
            continue;
        }
        if (const auto moved = MovedLeft(curve, distance)) {
            out.push_back(*moved);
        }
        const auto addAround = [&](const gp_XY& corner, double from, double turn) {
            out.push_back({corner + Direction(from) * distance, corner + Direction(from + turn) * distance, corner, distance, turn});
        };
        const gp_XY first = curve.Along(0.0);
        const gp_XY last = curve.Along(1.0);
        for (const FlatCurve& next : area) {
            if (next.isOpen && (next.end - curve.start).Modulus() < kSame) { // A wall ends here
                addAround(curve.start, AngleOf({first.Y(), -first.X()}), -std::numbers::pi);
            }
            if ((next.start - curve.end).Modulus() > kSame) {
                continue;
            }
            const gp_XY after = next.Along(0.0);
            const double bend = next.isOpen ? -std::numbers::pi : std::atan2(last.Crossed(after), last.Dot(after));
            if (bend * distance < -kSame) { // Around a corner that points into the area
                addAround(curve.end, AngleOf({-last.Y(), last.X()}), bend);
            }
        }
    }
    return out;
}

/// The curves, divided wherever they meet.
std::vector<FlatCurve> Divided(const std::vector<FlatCurve>& curves) {
    std::vector<FlatCurve> out;
    for (const FlatCurve& curve : curves) {
        std::vector<double> places{0.0, 1.0};
        const auto add = [&](const gp_XY& point) {
            if (const auto where = curve.Find(point)) {
                places.push_back(*where);
            }
        };
        for (const FlatCurve& other : curves) {
            if (&other == &curve) {
                continue;
            }
            add(other.start);
            add(other.end);
            for (const gp_XY& point : Crossings(curve, other)) {
                if (other.Find(point)) {
                    add(point);
                }
            }
        }
        std::sort(places.begin(), places.end());
        const double length = curve.radius > 0.0 ? curve.radius * std::abs(curve.turn) : (curve.end - curve.start).Modulus();
        double from = 0.0;
        for (const double to : places) {
            if ((to - from) * length > kSame) {
                out.push_back(curve.Part(from, to));
                from = to;
            }
        }
    }
    return out;
}

/// Leaves one of several equal curves, and none of two that run against each other.
std::vector<FlatCurve> WithoutDoubles(const std::vector<FlatCurve>& curves) {
    std::vector<FlatCurve> out;
    const auto near = [](const gp_XY& a, const gp_XY& b) { return (a - b).Modulus() < 2.0 * kSlack; };
    for (const FlatCurve& curve : curves) {
        bool isNew = true;
        for (auto other = out.begin(); other != out.end() && isNew; ++other) {
            if (!near(curve.At(0.5), other->At(0.5))) {
                continue;
            }
            if (near(curve.start, other->end) && near(curve.end, other->start) && !near(curve.start, curve.end)) {
                out.erase(other);
                isNew = false;
                break;
            }
            isNew = !(near(curve.start, other->start) && near(curve.end, other->end));
        }
        if (isNew) {
            out.push_back(curve);
        }
    }
    return out;
}

/// Joins the curves to closed loops. Curves that lead nowhere are left out.
std::vector<Outlines> Loops(std::vector<FlatCurve> curves) {
    std::vector<Outlines> out;
    while (!curves.empty()) {
        Outlines loop{curves.back()};
        curves.pop_back();
        while (!loop.empty() && (loop.back().end - loop.front().start).Modulus() > 2.0 * kSlack) {
            const gp_XY before = loop.back().Along(1.0);
            auto best = curves.end();
            double least = std::numeric_limits<double>::infinity();
            for (auto next = curves.begin(); next != curves.end(); ++next) {
                const gp_XY after = next->Along(0.0);
                const double bend = -std::atan2(before.Crossed(after), before.Dot(after)); // The first one on the left
                if ((next->start - loop.back().end).Modulus() < 2.0 * kSlack && bend < least) {
                    least = bend;
                    best = next;
                }
            }
            if (best == curves.end()) {
                loop.pop_back();
                continue;
            }
            loop.push_back(*best);
            curves.erase(best);
        }
        if (!loop.empty()) {
            out.push_back(std::move(loop));
        }
    }
    return out;
}

double AreaOf(const Outlines& loop) {
    double sum = 0.0;
    for (const FlatCurve& curve : loop) {
        sum += 0.5 * curve.start.Crossed(curve.end);
        sum += curve.radius > 0.0 ? 0.5 * curve.radius * curve.radius * (curve.turn - std::sin(curve.turn)) : 0.0;
    }
    return sum;
}

TopoDS_Wire WireOf(const Outlines& loop) {
    std::vector<TopoDS_Vertex> corners;
    for (const FlatCurve& curve : loop) {
        corners.push_back(BRepBuilderAPI_MakeVertex(gp_Pnt(curve.start.X(), curve.start.Y(), 0.0)).Vertex());
        BRep_Builder().UpdateVertex(corners.back(), 3.0 * kSlack);
    }
    BRepBuilderAPI_MakeWire wire;
    for (std::size_t i = 0; i < loop.size(); ++i) {
        const FlatCurve& curve = loop[i];
        const TopoDS_Vertex& from = corners[i];
        const TopoDS_Vertex& to = corners[(i + 1) % loop.size()];
        if (curve.radius <= 0.0) {
            wire.Add(BRepBuilderAPI_MakeEdge(from, to).Edge());
            continue;
        }
        const gp_Ax2 place(gp_Pnt(curve.centre.X(), curve.centre.Y(), 0.0), gp_Dir(0.0, 0.0, curve.turn > 0.0 ? 1.0 : -1.0),
                           gp_Dir(curve.start.X() - curve.centre.X(), curve.start.Y() - curve.centre.Y(), 0.0));
        const Handle(Geom_Curve) circle = new Geom_Circle(place, curve.radius);
        wire.Add(BRepBuilderAPI_MakeEdge(circle, from, to, 0.0, std::abs(curve.turn)).Edge());
    }
    return wire.IsDone() ? wire.Wire() : TopoDS_Wire();
}

} // namespace

gp_XY FlatCurve::At(double where) const {
    return radius > 0.0 ? centre + Direction(AngleOf(start - centre) + where * turn) * radius : start + (end - start) * where;
}

gp_XY FlatCurve::Along(double where) const {
    if (radius <= 0.0) {
        return (end - start).Normalized();
    }
    const gp_XY out = Direction(AngleOf(start - centre) + where * turn);
    return turn > 0.0 ? gp_XY(-out.Y(), out.X()) : gp_XY(out.Y(), -out.X());
}

double FlatCurve::DistanceTo(const gp_XY& point) const {
    if (radius <= 0.0) {
        const gp_XY line = end - start;
        const double where = std::clamp((point - start).Dot(line) / line.SquareModulus(), 0.0, 1.0);
        return (point - At(where)).Modulus();
    }
    double angle = (AngleOf(point - centre) - AngleOf(start - centre)) * (turn > 0.0 ? 1.0 : -1.0);
    angle -= kTurn * std::floor(angle / kTurn);
    return angle <= std::abs(turn) ? std::abs((point - centre).Modulus() - radius)
                                   : std::min((point - start).Modulus(), (point - end).Modulus());
}

std::optional<double> FlatCurve::Find(const gp_XY& point) const {
    if (DistanceTo(point) > kSame) {
        return std::nullopt;
    }
    if (radius <= 0.0) {
        return std::clamp((point - start).Dot(end - start) / (end - start).SquareModulus(), 0.0, 1.0);
    }
    double angle = (AngleOf(point - centre) - AngleOf(start - centre)) * (turn > 0.0 ? 1.0 : -1.0);
    angle -= kTurn * std::floor(angle / kTurn);
    if (angle > std::abs(turn)) { // Just beyond an end
        return (point - start).Modulus() < (point - end).Modulus() ? 0.0 : 1.0;
    }
    return angle / std::abs(turn);
}

FlatCurve FlatCurve::Part(double from, double to) const {
    FlatCurve out = *this;
    out.start = At(from);
    out.end = At(to);
    out.turn = turn * (to - from);
    return out;
}

std::optional<Outlines> OutlinesOf(const TopoDS_Face& face) {
    Outlines out;
    const TopoDS_Shape up = face.Oriented(TopAbs_FORWARD);
    const bool isDown = BRepAdaptor_Surface(TopoDS::Face(up)).Plane().Axis().Direction().Z() *
                            (BRepAdaptor_Surface(TopoDS::Face(up)).Plane().Direct() ? 1.0 : -1.0) <
                        0.0;
    for (TopExp_Explorer border(up, TopAbs_EDGE); border.More(); border.Next()) {
        const TopoDS_Edge& edge = TopoDS::Edge(border.Current());
        const BRepAdaptor_Curve curve(edge);
        const auto at = [&](double where) {
            const gp_Pnt point = curve.Value(curve.FirstParameter() + where * (curve.LastParameter() - curve.FirstParameter()));
            return gp_XY(point.X(), point.Y());
        };
        const bool isBack = (edge.Orientation() == TopAbs_REVERSED) != isDown;
        FlatCurve flat{at(isBack ? 1.0 : 0.0), at(isBack ? 0.0 : 1.0), {}};
        if (curve.GetType() == GeomAbs_Circle) {
            const gp_Circ circle = curve.Circle();
            flat.centre = gp_XY(circle.Location().X(), circle.Location().Y());
            flat.radius = circle.Radius();
            const double turn = (curve.LastParameter() - curve.FirstParameter()) * (circle.Axis().Direction().Z() > 0.0 ? 1.0 : -1.0);
            flat.turn = isBack ? -turn : turn;
        } else if (curve.GetType() != GeomAbs_Line) {
            return std::nullopt;
        }
        out.push_back(flat);
    }
    return out;
}

std::vector<TopoDS_Face> DeepInside(const std::vector<const Outlines*>& areas, double distance) {
    std::vector<FlatCurve> limits;
    for (const Outlines* area : areas) {
        const auto more = Limits(*area, distance);
        limits.insert(limits.end(), more.begin(), more.end());
    }
    std::vector<FlatCurve> parts = Divided(limits);
    std::erase_if(parts, [&](const FlatCurve& part) {
        return std::any_of(areas.begin(), areas.end(), [&](const Outlines* area) { return !IsDeepIn(*area, part.At(0.5), distance); });
    });
    std::vector<Outlines> outer;
    std::vector<Outlines> holes;
    for (Outlines& loop : Loops(WithoutDoubles(parts))) {
        const double area = AreaOf(loop);
        if (std::abs(area) > kSlack) {
            (area > 0.0 ? outer : holes).push_back(std::move(loop));
        }
    }
    std::sort(outer.begin(), outer.end(), [](const Outlines& a, const Outlines& b) { return AreaOf(a) < AreaOf(b); });
    std::vector<TopoDS_Face> out;
    for (const Outlines& loop : outer) {
        const TopoDS_Wire border = WireOf(loop);
        if (border.IsNull()) {
            return {};
        }
        BRepBuilderAPI_MakeFace face(gp_Pln(gp_Pnt(0.0, 0.0, 0.0), gp_Dir(0.0, 0.0, 1.0)), border, true);
        std::erase_if(holes, [&](const Outlines& hole) {
            const bool isIn = WindingAngle(loop, hole.front().At(0.5)) > std::numbers::pi;
            const TopoDS_Wire wire = isIn ? WireOf(hole) : TopoDS_Wire();
            if (!wire.IsNull()) {
                face.Add(wire);
            }
            return !wire.IsNull();
        });
        if (!face.IsDone()) {
            return {};
        }
        out.push_back(face.Face());
    }
    return out;
}

} // namespace spark3d::kernel::detail
