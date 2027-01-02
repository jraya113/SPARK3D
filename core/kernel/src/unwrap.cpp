#include "spark3d/kernel/unwrap.hpp"

#include "spark3d/kernel/mass_properties.hpp"
#include "occt_helpers.hpp"
#include "unwrap_parts.hpp"

#include <BRepAdaptor_Surface.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepTools.hxx>
#include <BRepTools_WireExplorer.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <ElCLib.hxx>
#include <GC_MakeArcOfCircle.hxx>
#include <Geom2d_Curve.hxx>
#include <GeomAPI_Interpolate.hxx>
#include <NCollection_HArray1.hxx>
#include <Precision.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Iterator.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Ax2.hxx>
#include <gp_Circ.hxx>
#include <gp_Pln.hxx>
#include <gp_Pnt2d.hxx>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <queue>
#include <utility>
#include <vector>

namespace spark3d::kernel::unwrapping {

namespace {

using Out = Result<Unwrapped>;

constexpr int kSamples = 128;      // Per edge of a face that lies flat exactly
constexpr double kExact = 1.0e-7;  // How far a border may leave a line or an arc, as a share of its length
constexpr double kSmooth = 3.0e-4; // The same for the border of a mesh, which is never quite even

/// Lays a plane, a cylinder or a cone out flat without stretching it, and puts it somewhere.
struct Layout {
    GeomAbs_SurfaceType type = GeomAbs_OtherSurface;
    double radius = 0.0; // Of a cylinder
    double slope = 0.0;  // Of a cone: the sine of half its angle
    double apex = 0.0;   // How far the tip of a cone lies before V = 0
    bool mirrored = false;
    double turn = 0.0;
    P2 shift{0.0, 0.0};

    [[nodiscard]] bool Exact() const {
        return type == GeomAbs_Plane || type == GeomAbs_Cylinder || type == GeomAbs_Cone;
    }
    [[nodiscard]] P2 Raw(const gp_Pnt2d& uv) const {
        if (type == GeomAbs_Cylinder) {
            return {radius * uv.X(), uv.Y()};
        }
        if (type == GeomAbs_Cone) {
            const double reach = uv.Y() + apex;
            return {reach * std::sin(uv.X() * slope), reach * std::cos(uv.X() * slope)};
        }
        return uv.XY();
    }
    [[nodiscard]] P2 At(const gp_Pnt2d& uv) const {
        const P2 raw = Raw(uv);
        return shift + Turned(mirrored ? P2(-raw.X(), raw.Y()) : raw, turn);
    }
};

gp_Pnt2d MiddleOf(const TopoDS_Face& face) {
    double u[2] = {0.0, 0.0}, v[2] = {0.0, 0.0};
    BRepTools::UVBounds(face, u[0], u[1], v[0], v[1]);
    return {0.5 * (u[0] + u[1]), 0.5 * (v[0] + v[1])};
}

Layout LayoutOf(const TopoDS_Face& face) {
    Layout lay;
    const BRepAdaptor_Surface surface(face, false);
    lay.type = surface.GetType();
    if (lay.type == GeomAbs_Cylinder) {
        lay.radius = surface.Cylinder().Radius();
    } else if (lay.type == GeomAbs_Cone) {
        lay.slope = std::sin(surface.Cone().SemiAngle());
        lay.apex = surface.Cone().RefRadius() / lay.slope;
    }
    // Seen from outside the body, so that the flat face is not a mirror image.
    const gp_Pnt2d middle = MiddleOf(face);
    const P2 along = lay.Raw(middle.Translated(gp_Vec2d(1.0e-3, 0.0))) - lay.Raw(middle);
    const P2 across = lay.Raw(middle.Translated(gp_Vec2d(0.0, 1.0e-3))) - lay.Raw(middle);
    lay.mirrored = (along.Crossed(across) < 0.0) != (face.Orientation() == TopAbs_REVERSED);
    return lay;
}

/// An edge as it lies in the flat face, in the direction of the edge. Empty when it cannot be read.
Line EdgeLine(const TopoDS_Edge& edge, const TopoDS_Face& face, const Layout& lay) {
    double first = 0.0, last = 0.0;
    const Handle(Geom2d_Curve) curve = BRep_Tool::CurveOnSurface(edge, face, first, last);
    Line line;
    for (int i = 0; !curve.IsNull() && i <= kSamples; ++i) {
        const int step = edge.Orientation() == TopAbs_REVERSED ? kSamples - i : i;
        line.push_back(lay.At(curve->Value(first + (last - first) * step / kSamples)));
    }
    return line;
}

/// The borders of a face laid out flat. Empty when its edges do not follow each other in a plain way.
Piece LaidOut(const TopoDS_Face& face, const Layout& lay, double tolerance) {
    Piece piece;
    const TopoDS_Face forward = TopoDS::Face(face.Oriented(TopAbs_FORWARD));
    for (TopoDS_Iterator wire(forward); wire.More(); wire.Next()) {
        if (wire.Value().ShapeType() != TopAbs_WIRE) {
            continue;
        }
        Loop loop;
        int found = 0;
        for (BRepTools_WireExplorer edge(TopoDS::Wire(wire.Value()), forward); edge.More(); edge.Next(), ++found) {
            if (!BRep_Tool::Degenerated(edge.Current())) {
                loop.push_back(EdgeLine(edge.Current(), forward, lay));
            }
        }
        if (found != wire.Value().NbChildren() || loop.empty()) {
            return {};
        }
        for (std::size_t i = 0; i < loop.size(); ++i) {
            const Line& next = loop[(i + 1) % loop.size()];
            if (loop[i].empty() || next.empty() || (loop[i].back() - next.front()).Modulus() > tolerance) {
                return {};
            }
            loop[i].back() = next.front();
        }
        piece.push_back(std::move(loop));
    }
    return piece;
}

/// Puts face `b` beside face `a`, which has its place, so that their shared edge falls together.
/// False when the edge has another shape in the two flat faces.
bool PutBeside(const TopoDS_Shape& shared, const TopoDS_Face& a, const Layout& layA, const TopoDS_Face& b, Layout& layB,
               double tolerance) {
    const TopoDS_Edge edge = TopoDS::Edge(shared.Oriented(TopAbs_FORWARD));
    const Line there = EdgeLine(edge, a, layA);
    const Line here = EdgeLine(edge, b, layB);
    if (!layA.Exact() || !layB.Exact() || there.empty() || here.empty()) {
        return false;
    }
    const P2 from = here[kSamples / 2] - here[0];
    const P2 to = there[kSamples / 2] - there[0];
    if (from.Modulus() < tolerance) {
        return false;
    }
    layB.turn = std::atan2(to.Y(), to.X()) - std::atan2(from.Y(), from.X());
    layB.shift = there[0] - Turned(here[0], layB.turn);
    for (std::size_t i = 0; i < here.size(); ++i) {
        if ((layB.shift + Turned(here[i], layB.turn) - there[i]).Modulus() > tolerance) {
            return false;
        }
    }
    return true;
}

/// The area inside a loop, negative when it runs clockwise. `middle` gets area times center of area.
double AreaOf(const Loop& loop, P2* middle = nullptr) {
    double area = 0.0;
    for (const Line& line : loop) {
        for (std::size_t i = 0; i + 1 < line.size(); ++i) {
            const double part = 0.5 * line[i].Crossed(line[i + 1]);
            area += part;
            if (middle) {
                *middle += (line[i] + line[i + 1]) * (part / 3.0);
            }
        }
    }
    return area;
}

/// True when two borders cross, which means that flat faces would lie on top of each other. Every
/// border is taken a little way `inward` first, so that faces which only touch do not count.
bool Crossing(const std::vector<Piece>& pieces, double inward) {
    struct Part {
        P2 from, to; // On the border
        P2 a, b;     // Inward from there
    };
    std::vector<Part> parts;
    for (const Piece& piece : pieces) {
        double largest = 0.0;
        for (const Loop& loop : piece) {
            largest = std::abs(AreaOf(loop)) > std::abs(largest) ? AreaOf(loop) : largest;
        }
        for (const Loop& loop : piece) {
            for (const Line& line : loop) {
                const std::size_t step = std::max<std::size_t>(line.size() / 16, 1);
                for (std::size_t i = 0; i + 1 < line.size(); i += step) {
                    const P2& to = line[std::min(i + step, line.size() - 1)];
                    const P2 along = to - line[i];
                    if (along.Modulus() > 0.0) {
                        const double share = (largest < 0.0 ? -inward : inward) / along.Modulus();
                        const P2 move(-along.Y() * share, along.X() * share);
                        parts.push_back({line[i], to, line[i] + move, to + move});
                    }
                }
            }
        }
    }
    const auto low = [](const Part& part) { return std::min(part.a.X(), part.b.X()); };
    std::sort(parts.begin(), parts.end(), [&](const Part& l, const Part& r) { return low(l) < low(r); });
    const auto side = [](const Part& of, const P2& p) { return (of.b - of.a).Crossed(p - of.a); };
    const auto same = [](const P2& p, const P2& q) { return p.X() == q.X() && p.Y() == q.Y(); };
    for (std::size_t i = 0; i < parts.size(); ++i) {
        const Part& one = parts[i];
        for (std::size_t j = i + 1; j < parts.size() && low(parts[j]) <= std::max(one.a.X(), one.b.X()); ++j) {
            const Part& other = parts[j];
            const bool areNeighbors = same(one.from, other.from) || same(one.from, other.to) ||
                                      same(one.to, other.from) || same(one.to, other.to);
            if (!areNeighbors && side(one, other.a) * side(one, other.b) < 0.0 &&
                side(other, one.a) * side(other, one.b) < 0.0) {
                return true;
            }
        }
    }
    return false;
}

/// A flat edge through the points: a line or an arc where they lie on one, a smooth curve else.
TopoDS_Edge FlatEdge(const Line& line, const gp_Ax2& frame, double share) {
    const auto at = [&](const P2& p) { return ElCLib::To3d(frame, gp_Pnt2d(p)); };
    const std::size_t last = line.size() - 1;
    double length = 0.0;
    for (std::size_t i = 0; i < last; ++i) {
        length += (line[i + 1] - line[i]).Modulus();
    }
    if (length < Precision::Confusion()) {
        return {};
    }
    const P2& a = line.front();
    const P2& b = line.back();
    const bool closed = (b - a).Modulus() < 1.0e-9 * length;
    const auto within = [&](const auto& distance) {
        return std::all_of(line.begin(), line.end(),
                           [&](const P2& p) { return std::abs(distance(p)) < share * length; });
    };
    if (!closed && within([&](const P2& p) { return (b - a).Crossed(p - a) / (b - a).Modulus(); })) {
        return BRepBuilderAPI_MakeEdge(at(a), at(b)).Edge();
    }
    // The circle through three of the points.
    const P2 p = line[closed ? last / 3 : last / 2] - a;
    const P2 q = (closed ? line[2 * last / 3] : b) - a;
    if (const double twice = 2.0 * p.Crossed(q); std::abs(twice) > 1.0e-12 * length * length) {
        const P2 out((p.SquareModulus() * q.Y() - q.SquareModulus() * p.Y()) / twice,
                     (q.SquareModulus() * p.X() - p.SquareModulus() * q.X()) / twice);
        const P2 center = a + out;
        if (within([&](const P2& on) { return (on - center).Modulus() - out.Modulus(); })) {
            if (closed) {
                const gp_Dir axis = twice > 0.0 ? frame.Direction() : frame.Direction().Reversed();
                const gp_Ax2 around(at(center), axis, gp_Vec(at(center), at(a)));
                return BRepBuilderAPI_MakeEdge(gp_Circ(around, out.Modulus())).Edge();
            }
            GC_MakeArcOfCircle arc(at(a), at(line[last / 2]), at(b));
            return arc.IsDone() ? BRepBuilderAPI_MakeEdge(arc.Value(), at(a), at(b)).Edge() : TopoDS_Edge();
        }
    }
    std::vector<gp_Pnt> through{at(a)};
    for (std::size_t i = 1; i < last; ++i) {
        if (at(line[i]).Distance(through.back()) > 1.0e-7 * length && at(line[i]).Distance(at(b)) > 1.0e-7 * length) {
            through.push_back(at(line[i]));
        }
    }
    if (!closed) {
        through.push_back(at(b));
    }
    Handle(NCollection_HArray1<gp_Pnt>) points = new NCollection_HArray1<gp_Pnt>(1, static_cast<int>(through.size()));
    std::copy(through.begin(), through.end(), points->begin());
    GeomAPI_Interpolate curve(points, closed, 1.0e-9);
    curve.Perform();
    if (!curve.IsDone()) {
        return {};
    }
    return closed ? BRepBuilderAPI_MakeEdge(curve.Curve()).Edge()
                  : BRepBuilderAPI_MakeEdge(curve.Curve(), at(a), at(b)).Edge();
}

/// One flat face from its borders. Null when a border cannot be made.
TopoDS_Shape FlatFace(const Piece& piece, const gp_Ax2& frame, double share) {
    std::vector<std::pair<double, TopoDS_Wire>> wires;
    for (const Loop& loop : piece) {
        BRepBuilderAPI_MakeWire wire;
        for (const Line& line : loop) {
            const TopoDS_Edge edge = FlatEdge(line, frame, share);
            if (edge.IsNull()) {
                return {};
            }
            wire.Add(edge);
        }
        if (!wire.IsDone()) {
            return {};
        }
        wires.emplace_back(AreaOf(loop), wire.Wire());
    }
    if (wires.empty()) {
        return {};
    }
    // The largest loop is the outline and runs to the left. The others are holes and run to the right.
    std::sort(wires.begin(), wires.end(),
              [](const auto& l, const auto& r) { return std::abs(l.first) > std::abs(r.first); });
    const auto turning = [](const std::pair<double, TopoDS_Wire>& wire, bool left) {
        return (wire.first > 0.0) == left ? wire.second : TopoDS::Wire(wire.second.Reversed());
    };
    TopoDS_Face face = BRepBuilderAPI_MakeFace(gp_Pln(gp_Ax3(frame)), turning(wires[0], true), true).Face();
    for (std::size_t i = 1; i < wires.size(); ++i) {
        face = BRepBuilderAPI_MakeFace(face, turning(wires[i], false)).Face();
    }
    return face;
}

} // namespace

P2 Turned(const P2& p, double angle) {
    const double c = std::cos(angle);
    const double s = std::sin(angle);
    return {c * p.X() - s * p.Y(), s * p.X() + c * p.Y()};
}

} // namespace spark3d::kernel::unwrapping

namespace spark3d::kernel {

using namespace unwrapping;

namespace {

/// Lays faces flat
class Unwrapping {
public:
    Unwrapping(const Shape& body, const std::vector<int>& indices, const Plane3& place) : body_(body), indices_(indices), place_(place) {}

    Result<Unwrapped> Run();

private:
    void LayOut();
    std::string MakeFaces();

    const Shape& body_;
    const std::vector<int>& indices_;
    const Plane3& place_;
    std::vector<TopoDS_Face> faces_;
    Unwrapped result_;
    double size_ = 0.0;
    double tolerance_ = 0.0;
    std::vector<Layout> lays_;
    std::vector<char> placed_;
    bool isExact_ = false;
    std::vector<Piece> pieces_;
    const char* overlap_ = nullptr;
    BRepBuilderAPI_Sewing sewing_;
    TopoDS_Shape flat_;
};

Result<Unwrapped> Unwrapping::Run() {
    {
        const ShapeMap all = SubShapes(UnwrapShape(body_), TopAbs_FACE);
        Bnd_Box box;
        for (const int index : indices_) {
            if (index < 0 || index >= all.Extent()) {
                return Out::Failure("A face is missing");
            }
            const TopoDS_Face face = TopoDS::Face(all(index + 1));
            if (std::none_of(faces_.begin(), faces_.end(), [&](const TopoDS_Face& f) { return f.IsSame(face); })) {
                faces_.push_back(face);
                BRepBndLib::AddOptimal(face, box, false);
                result_.sourceArea += SurfaceProperties(face).Mass();
            }
        }
        if (faces_.empty()) {
            return Out::Failure("Select at least one face");
        }
        size_ = std::sqrt(box.SquareExtent());
        tolerance_ = 1.0e-6 * size_;

        LayOut();
        if (std::count(placed_.begin(), placed_.end(), 1) != static_cast<std::ptrdiff_t>(faces_.size())) {
            return Out::Failure("The faces must meet along shared edges");
        }

        if (const std::string problem = MakeFaces(); !problem.empty()) {
            return Out::Failure(problem);
        }
        if (pieces_.size() > 1) {
            sewing_.Perform();
            flat_ = sewing_.SewedShape();
        }
        if (flat_.IsNull() || !BRepCheck_Analyzer(flat_, true).IsValid()) {
            return Out::Failure(overlap_);
        }
        result_.area = SurfaceProperties(flat_).Mass();
        result_.shape = WrapShape(flat_);
        return Out::Success(result_);
    }
}

void Unwrapping::LayOut() {
    // Face by face, each beside one that has its place already. A ring of faces stays open where
    // it would close, because the last face is put beside one neighbor only.
    ShapeMap edges;
    std::vector<std::vector<std::size_t>> owners;
    for (std::size_t i = 0; i < faces_.size(); ++i) {
        lays_.push_back(LayoutOf(faces_[i]));
        for (TopExp_Explorer edge(faces_[i], TopAbs_EDGE); edge.More(); edge.Next()) {
            const std::size_t at = static_cast<std::size_t>(edges.Add(edge.Current())) - 1;
            owners.resize(std::max(owners.size(), at + 1));
            if (owners[at].empty() || owners[at].back() != i) {
                owners[at].push_back(i);
            }
        }
    }
    placed_ = std::vector<char>(faces_.size(), 0);
    std::queue<std::size_t> waiting({0});
    placed_[0] = 1;
    isExact_ = lays_[0].Exact();
    for (; !waiting.empty(); waiting.pop()) {
        const std::size_t a = waiting.front();
        for (TopExp_Explorer edge(faces_[a], TopAbs_EDGE); edge.More(); edge.Next()) {
            for (const std::size_t b : owners[static_cast<std::size_t>(edges.FindIndex(edge.Current())) - 1]) {
                if (!placed_[b]) {
                    placed_[b] = 1;
                    waiting.push(b);
                    isExact_ = isExact_ && PutBeside(edge.Current(), faces_[a], lays_[a], faces_[b], lays_[b], tolerance_);
                }
            }
        }
    }
}

std::string Unwrapping::MakeFaces() {
    P2 middle(0.0, 0.0);
    P2 along(1.0, 0.0); // Where U of the first face points in the flat faces
    for (std::size_t i = 0; isExact_ && i < faces_.size(); ++i) {
        pieces_.push_back(LaidOut(faces_[i], lays_[i], 100.0 * tolerance_));
        isExact_ = !pieces_.back().empty();
    }
    if (isExact_) {
        double area = 0.0;
        for (const Loop& loop : pieces_[0]) {
            area += AreaOf(loop, &middle);
        }
        middle /= area;
        const gp_Pnt2d uv = MiddleOf(faces_[0]);
        along = lays_[0].At(uv.Translated(gp_Vec2d(1.0e-3, 0.0))) - lays_[0].At(uv);
    } else {
        pieces_.assign(1, FlatMesh(faces_, size_, result_, middle, along));
        if (pieces_[0].empty()) {
            return "The faces go all the way around. Leave some out, so that they can be laid flat";
        }
    }
    overlap_ = "The faces would lie on top of each other when laid flat. Choose fewer faces";
    if (Crossing(pieces_, 10.0 * tolerance_)) {
        return overlap_;
    }

    const double turn = along.Modulus() > 0.0 ? -std::atan2(along.Y(), along.X()) : 0.0;
    const gp_Dir normal = ToDirection(place_.normal);
    const gp_Vec x = ToVector(place_.xDir);
    const gp_Ax2 frame = x.Magnitude() > 0.0 && x.CrossMagnitude(normal) > 1.0e-9 * x.Magnitude()
                             ? gp_Ax2(ToPoint(place_.origin), normal, gp_Dir(x))
                             : gp_Ax2(ToPoint(place_.origin), normal);
    sewing_ = BRepBuilderAPI_Sewing(std::max(tolerance_, 1.0e-6));
    for (Piece& piece : pieces_) {
        for (Loop& loop : piece) {
            for (Line& line : loop) {
                for (P2& p : line) {
                    p = Turned(p - middle, turn);
                }
            }
        }
        flat_ = FlatFace(piece, frame, isExact_ ? kExact : kSmooth);
        if (flat_.IsNull()) {
            return "The border of the flat faces could not be drawn";
        }
        sewing_.Add(flat_);
    }
    return {};
}

} // namespace

Result<Unwrapped> UnwrapFaces(const Shape& body, const std::vector<int>& indices, const Plane3& place) {
    return Guarded("The faces could not be laid flat", [&]() { return Unwrapping(body, indices, place).Run(); });
}

} // namespace spark3d::kernel
