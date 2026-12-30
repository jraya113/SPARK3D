#include "spark3d/kernel/flat_outline.hpp"

#include "occt_helpers.hpp"
#include "spark3d/kernel/occt_shape.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepGProp.hxx>
#include <BRepOffsetAPI_MakeOffset.hxx>
#include <BRepTools.hxx>
#include <BRepTools_WireExplorer.hxx>
#include <GC_MakeArcOfCircle.hxx>
#include <GProp_GProps.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Ax3.hxx>
#include <gp_Circ.hxx>
#include <gp_Pln.hxx>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>

namespace spark3d::kernel {

namespace {

constexpr double kTurn = 2.0 * std::numbers::pi;

/// Turns places in space into places on a flat face, seen from outside
class Flattener {
public:
    explicit Flattener(const gp_Ax3& axes) : axes_(axes) {}

    [[nodiscard]] Vec2 At(const gp_Pnt& p) const {
        const gp_Vec to(axes_.Location(), p);
        return {to.Dot(gp_Vec(axes_.XDirection())), to.Dot(gp_Vec(axes_.YDirection()))};
    }
    [[nodiscard]] bool LooksDown(const gp_Dir& axis) const { return axis.Dot(axes_.Direction()) < 0.0; }

private:
    gp_Ax3 axes_;
};

double CrossSum(const PathLoop& loop) {
    double sum = 0.0;
    for (const auto& piece : loop) {
        const int count = piece.turn == 0.0 ? 1 : std::max(8, static_cast<int>(std::abs(piece.turn) * 16.0));
        for (int i = 0; i < count; ++i) {
            const Vec2 a = piece.At(static_cast<double>(i) / count);
            const Vec2 b = piece.At(static_cast<double>(i + 1) / count);
            sum += a.u * b.v - b.u * a.v;
        }
    }
    return sum;
}

PathLoop Reversed(PathLoop loop) {
    std::reverse(loop.begin(), loop.end());
    for (auto& piece : loop) {
        std::swap(piece.from, piece.to);
        piece.turn = -piece.turn;
    }
    return loop;
}

/// The arc through three points, or a line when they are straight enough
PathPiece Through(const Vec2& a, const Vec2& b, const Vec2& c, double tolerance) {
    PathPiece out{a, c, {}, 0.0};
    const double chord = std::hypot(c.u - a.u, c.v - a.v);
    const double cross = (b.u - a.u) * (c.v - a.v) - (b.v - a.v) * (c.u - a.u);
    if (chord < 1.0e-9 || std::abs(cross) / chord < tolerance * 0.1) {
        return out;
    }
    const double b2 = (b.u - a.u) * (b.u - a.u) + (b.v - a.v) * (b.v - a.v);
    const double c2 = chord * chord;
    out.center = {a.u + ((c.v - a.v) * b2 - (b.v - a.v) * c2) / (2.0 * cross),
                  a.v + ((b.u - a.u) * c2 - (c.u - a.u) * b2) / (2.0 * cross)};
    double turn = std::atan2(c.v - out.center.v, c.u - out.center.u) - std::atan2(a.v - out.center.v, a.u - out.center.u);
    if (cross > 0.0 && turn < 0.0) {
        turn += kTurn;
    } else if (cross < 0.0 && turn > 0.0) {
        turn -= kTurn;
    }
    out.turn = turn;
    return out;
}

/// Arcs that follow the curve from `first` to `last` closely
void AddArcs(const BRepAdaptor_Curve& curve, double first, double last, const Flattener& flat, double tolerance, int depth,
             PathLoop& out) {
    const auto at = [&](double part) { return flat.At(curve.Value(first + (last - first) * part)); };
    const PathPiece piece = Through(at(0.0), at(0.5), at(1.0), tolerance);
    double most = 0.0;
    for (const double part : {0.125, 0.25, 0.375, 0.625, 0.75, 0.875}) {
        const Vec2 p = at(part);
        if (piece.turn == 0.0) {
            const double du = piece.to.u - piece.from.u;
            const double dv = piece.to.v - piece.from.v;
            const double length = std::hypot(du, dv);
            const double off = length > 0.0 ? std::abs((p.u - piece.from.u) * dv - (p.v - piece.from.v) * du) / length
                                            : std::hypot(p.u - piece.from.u, p.v - piece.from.v);
            most = std::max(most, off);
        } else {
            const double radius = std::hypot(piece.from.u - piece.center.u, piece.from.v - piece.center.v);
            most = std::max(most, std::abs(std::hypot(p.u - piece.center.u, p.v - piece.center.v) - radius));
        }
    }
    if ((most > tolerance || std::abs(piece.turn) > 3.0 || piece.Length() < 1.0e-9) && depth < 12) {
        const double middle = (first + last) / 2.0;
        AddArcs(curve, first, middle, flat, tolerance, depth + 1, out);
        AddArcs(curve, middle, last, flat, tolerance, depth + 1, out);
    } else if (piece.Length() > 1.0e-9) {
        out.push_back(piece);
    }
}

void AddEdge(const TopoDS_Edge& edge, const Flattener& flat, double tolerance, PathLoop& out) {
    const BRepAdaptor_Curve curve(edge);
    double first = curve.FirstParameter();
    double last = curve.LastParameter();
    if (edge.Orientation() == TopAbs_REVERSED) {
        std::swap(first, last);
    }
    if (curve.GetType() == GeomAbs_Line) {
        out.push_back({flat.At(curve.Value(first)), flat.At(curve.Value(last)), {}, 0.0});
    } else if (curve.GetType() == GeomAbs_Circle) {
        PathPiece piece{flat.At(curve.Value(first)), flat.At(curve.Value(last)), flat.At(curve.Circle().Location()), last - first};
        if (flat.LooksDown(curve.Circle().Axis().Direction())) {
            piece.turn = -piece.turn;
        }
        out.push_back(piece);
    } else {
        // In parts at first, because a closed curve has no arc of its own
        constexpr int kParts = 4;
        for (int i = 0; i < kParts; ++i) {
            AddArcs(curve, first + (last - first) * i / kParts, first + (last - first) * (i + 1) / kParts, flat, tolerance, 0, out);
        }
    }
}

std::optional<PathLoop> LoopOf(const TopoDS_Wire& wire, const Flattener& flat, double tolerance) {
    PathLoop out;
    int edges = 0;
    for (BRepTools_WireExplorer at(wire); at.More(); at.Next(), ++edges) {
        AddEdge(at.Current(), flat, tolerance, out);
    }
    if (out.empty() || edges != SubShapes(wire, TopAbs_EDGE).Extent()) {
        return std::nullopt;
    }
    for (std::size_t i = 0; i < out.size(); ++i) { // Meets exactly, so that programs have no gaps
        const auto& next = out[(i + 1) % out.size()].from;
        if (std::hypot(out[i].to.u - next.u, out[i].to.v - next.v) > 0.01) {
            return std::nullopt;
        }
        if (out.size() > 1) {
            out[i].to = next;
        }
    }
    return out;
}

double AreaOf(const TopoDS_Shape& face) {
    GProp_GProps sums;
    BRepGProp::SurfaceProperties(face, sums);
    return std::abs(sums.Mass());
}

Result<FlatOutline> OutlineOfFace(const TopoDS_Face& face, const Flattener& flat, double tolerance) {
    FlatOutline out;
    out.area = AreaOf(face);
    const TopoDS_Wire outer = BRepTools::OuterWire(face);
    const ShapeMap wires = SubShapes(face, TopAbs_WIRE);
    for (int i = 1; i <= wires.Extent(); ++i) {
        const auto& wire = TopoDS::Wire(wires.FindKey(i));
        auto loop = LoopOf(wire, flat, tolerance);
        if (!loop) {
            return Result<FlatOutline>::Failure("The outline of the body has a gap.");
        }
        const bool isOuter = wire.IsSame(outer);
        if ((CrossSum(*loop) > 0.0) != isOuter) {
            loop = Reversed(std::move(*loop));
        }
        if (isOuter) {
            out.border = std::move(*loop);
        } else {
            out.holes.push_back(std::move(*loop));
        }
    }
    return Result<FlatOutline>::Success(std::move(out));
}

struct Side {
    TopoDS_Face face;
    gp_Ax3 axes; // The direction points out of the body
    double area = 0.0;
};

std::vector<Side> SidesOf(const TopoDS_Shape& body) {
    std::vector<Side> out;
    const ShapeMap faces = SubShapes(body, TopAbs_FACE);
    for (int i = 1; i <= faces.Extent(); ++i) {
        const auto& face = TopoDS::Face(faces.FindKey(i));
        const BRepAdaptor_Surface surface(face);
        if (surface.GetType() != GeomAbs_Plane) {
            continue;
        }
        gp_Ax3 axes = surface.Plane().Position();
        const bool isLeft = !axes.Direct();
        gp_Dir outside = isLeft ? axes.XDirection().Crossed(axes.YDirection()) : axes.Direction();
        if (face.Orientation() == TopAbs_REVERSED) {
            outside.Reverse();
        }
        out.push_back({face, gp_Ax3(axes.Location(), outside, axes.XDirection()), AreaOf(face)});
    }
    std::stable_sort(out.begin(), out.end(), [](const Side& a, const Side& b) { return a.area > b.area; });
    return out;
}

TopoDS_Wire WireOf(const PathLoop& loop) {
    const auto point = [](const Vec2& p) { return gp_Pnt(p.u, p.v, 0.0); };
    BRepBuilderAPI_MakeWire wire;
    for (const auto& piece : loop) {
        // Whole circles become two halves
        const int parts = std::abs(piece.turn) > 0.9 * kTurn ? 2 : 1;
        for (int i = 0; i < parts; ++i) {
            const Vec2 a = piece.At(static_cast<double>(i) / parts);
            const Vec2 b = piece.At(static_cast<double>(i + 1) / parts);
            if (piece.turn == 0.0) {
                wire.Add(BRepBuilderAPI_MakeEdge(point(a), point(b)).Edge());
            } else {
                const GC_MakeArcOfCircle arc(point(a), point(piece.At((i + 0.5) / parts)), point(b));
                if (!arc.IsDone()) {
                    return {};
                }
                wire.Add(BRepBuilderAPI_MakeEdge(arc.Value()).Edge());
            }
        }
    }
    return wire.IsDone() ? wire.Wire() : TopoDS_Wire();
}

} // namespace

double PathPiece::Length() const noexcept {
    return turn == 0.0 ? std::hypot(to.u - from.u, to.v - from.v)
                       : std::hypot(from.u - center.u, from.v - center.v) * std::abs(turn);
}

Vec2 PathPiece::At(double part) const noexcept {
    if (part <= 0.0) {
        return from;
    }
    if (part >= 1.0) {
        return to;
    }
    if (turn == 0.0) {
        return {from.u + (to.u - from.u) * part, from.v + (to.v - from.v) * part};
    }
    const double radius = std::hypot(from.u - center.u, from.v - center.v);
    const double angle = std::atan2(from.v - center.v, from.u - center.u) + turn * part;
    return {center.u + radius * std::cos(angle), center.v + radius * std::sin(angle)};
}

Result<FlatOutline> FindFlatOutline(const Shape& body, double tolerance) {
    const TopoDS_Shape& shape = OcctShape(body);
    if (shape.IsNull() || SubShapes(shape, TopAbs_SOLID).Extent() != 1) {
        return Result<FlatOutline>::Failure("Pick a single solid body.");
    }
    return Guarded("The outline of the body could not be found", [&]() {
        const auto sides = SidesOf(shape);
        for (std::size_t i = 0; i < sides.size(); ++i) {
            for (std::size_t j = i + 1; j < sides.size(); ++j) {
                const gp_Dir& normal = sides[i].axes.Direction();
                const double thickness = -gp_Vec(sides[i].axes.Location(), sides[j].axes.Location()).Dot(gp_Vec(normal));
                if (!normal.IsOpposite(sides[j].axes.Direction(), 1.0e-6) || thickness < 1.0e-4) {
                    continue;
                }
                auto out = OutlineOfFace(sides[i].face, Flattener(sides[i].axes), tolerance);
                if (out) {
                    GProp_GProps sums;
                    BRepGProp::VolumeProperties(shape, sums);
                    out.value.thickness = thickness;
                    const double upright = out.value.area * thickness;
                    out.value.isExact = std::abs(std::abs(sums.Mass()) - upright) < 1.0e-4 * upright;
                }
                return out;
            }
        }
        return Result<FlatOutline>::Failure("The body has no two flat sides that lie opposite each other.");
    });
}

Result<FlatOutline> OutlineOf(const std::vector<ProfileCurve>& curves, double tolerance) {
    const auto made = MakeProfileFaces(curves, Plane3{});
    if (!made) {
        return Result<FlatOutline>::Failure(made.error);
    }
    return Guarded("The outline could not be read", [&]() {
        const ShapeMap faces = SubShapes(OcctShape(made.value), TopAbs_FACE);
        if (faces.Extent() != 1) {
            return Result<FlatOutline>::Failure("The curves must enclose a single area.");
        }
        return OutlineOfFace(TopoDS::Face(faces.FindKey(1)), Flattener(gp_Ax3()), tolerance);
    });
}

Result<std::vector<PathLoop>> OffsetLoop(const PathLoop& loop, double distance) {
    using Loops = Result<std::vector<PathLoop>>;
    if (loop.empty() || !std::isfinite(distance)) {
        return Loops::Failure("There is no line to move.");
    }
    if (std::abs(distance) < 1.0e-9) {
        return Loops::Success({loop});
    }
    return Guarded("The line beside the outline could not be made", [&]() {
        const TopoDS_Wire wire = WireOf(loop);
        if (wire.IsNull()) {
            return Loops::Failure("The outline has a gap.");
        }
        const BRepBuilderAPI_MakeFace face(gp_Pln(), wire, true);
        if (!face.IsDone()) {
            return Loops::Failure("The outline does not enclose an area.");
        }
        BRepOffsetAPI_MakeOffset offset(face.Face(), GeomAbs_Arc);
        offset.Perform(distance);
        std::vector<PathLoop> out;
        if (!offset.IsDone()) {
            return distance < 0.0 ? Loops::Success({}) : Loops::Failure("The line beside the outline could not be made.");
        }
        const bool isLeft = CrossSum(loop) > 0.0;
        const ShapeMap wires = SubShapes(offset.Shape(), TopAbs_WIRE);
        for (int i = 1; i <= wires.Extent(); ++i) {
            auto made = LoopOf(TopoDS::Wire(wires.FindKey(i)), Flattener(gp_Ax3()), 0.001);
            if (!made) {
                return Loops::Failure("The line beside the outline has a gap.");
            }
            out.push_back((CrossSum(*made) > 0.0) == isLeft ? std::move(*made) : Reversed(std::move(*made)));
        }
        return Loops::Success(std::move(out));
    });
}

} // namespace spark3d::kernel
