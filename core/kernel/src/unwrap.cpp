#include "spark3d/kernel/unwrap.hpp"

#include "mass_properties.hpp"
#include "occt_helpers.hpp"

#include <BRepAdaptor_Surface.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRepTools.hxx>
#include <BRepTools_WireExplorer.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <ElCLib.hxx>
#include <GC_MakeArcOfCircle.hxx>
#include <Geom2d_Curve.hxx>
#include <GeomAPI_Interpolate.hxx>
#include <Geom_TrimmedCurve.hxx>
#include <NCollection_HArray1.hxx>
#include <Poly_Triangulation.hxx>
#include <Precision.hxx>
#include <TopExp_Explorer.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Iterator.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Ax2.hxx>
#include <gp_Circ.hxx>
#include <gp_Pln.hxx>
#include <gp_Pnt2d.hxx>
#include <gp_XY.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <queue>
#include <utility>
#include <vector>

namespace spark3d::kernel {
namespace {

using Out = Result<Unwrapped>;
using P2 = gp_XY;
using Line = std::vector<P2>;    // Points along one edge of a flat border
using Loop = std::vector<Line>;  // Closed: every line ends where the next one starts
using Piece = std::vector<Loop>; // The outline of one flat face, and its holes

constexpr int kSamples = 128;      // Per edge of a face that lies flat exactly
constexpr double kExact = 1.0e-7;  // How far a border may leave a line or an arc, as a share of its length
constexpr double kSmooth = 3.0e-4; // The same for the border of a mesh, which is never quite even
constexpr double kCorner = 0.35;   // A border of a mesh that turns more than this, in radians, has a corner
constexpr double kChord = 1.0e-3;  // How far a triangle may leave its face, as a share of the size of the faces
constexpr double kBend = 0.15;     // The most that the mesh turns from one triangle to the next, in radians
constexpr int kRounds = 80;        // Of making a mesh rigid
constexpr int kSteps = 25;         // Of the solver in each round

P2 Turned(const P2& p, double angle) {
    const double c = std::cos(angle);
    const double s = std::sin(angle);
    return {c * p.X() - s * p.Y(), s * p.X() + c * p.Y()};
}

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

/// The faces as triangles that share their nodes along shared edges, seen from outside.
struct Mesh {
    std::vector<gp_Pnt> at;
    std::vector<std::array<int, 3>> triangles;
    std::vector<std::array<P2, 3>> uv; // Of the triangles of the first face, which come first
};

Mesh MeshOf(const std::vector<TopoDS_Face>& faces, double size) {
    TopoDS_Compound all;
    BRep_Builder().MakeCompound(all);
    for (const TopoDS_Face& face : faces) {
        BRep_Builder().Add(all, face);
    }
    const TopoDS_Shape copy = BRepBuilderAPI_Copy(all).Shape(); // Meshing writes to the shape it is given.
    BRepMesh_IncrementalMesh(copy, kChord * size, false, kBend, false);
    Mesh mesh;
    std::map<std::array<long long, 3>, int> known;
    const double grid = 1.0e-7 * size;
    bool isFirst = true;
    for (TopoDS_Iterator face(copy); face.More(); face.Next(), isFirst = false) {
        TopLoc_Location location;
        const Handle(Poly_Triangulation) triangulation = BRep_Tool::Triangulation(TopoDS::Face(face.Value()), location);
        if (triangulation.IsNull()) {
            return {};
        }
        std::vector<int> ids;
        for (int i = 1; i <= triangulation->NbNodes(); ++i) {
            const gp_Pnt p = triangulation->Node(i).Transformed(location.Transformation());
            const auto [place, isNew] =
                known.try_emplace({std::llround(p.X() / grid), std::llround(p.Y() / grid), std::llround(p.Z() / grid)},
                                  static_cast<int>(mesh.at.size()));
            if (isNew) {
                mesh.at.push_back(p);
            }
            ids.push_back(place->second);
        }
        for (int i = 1; i <= triangulation->NbTriangles(); ++i) {
            int a = 0, b = 0, c = 0;
            triangulation->Triangle(i).Get(a, b, c);
            if (face.Value().Orientation() == TopAbs_REVERSED) {
                std::swap(b, c);
            }
            // The triangles at the tip of a cone or the pole of a sphere have no size.
            if (ids[a - 1] == ids[b - 1] || ids[b - 1] == ids[c - 1] || ids[c - 1] == ids[a - 1]) {
                continue;
            }
            mesh.triangles.push_back({ids[a - 1], ids[b - 1], ids[c - 1]});
            if (isFirst && triangulation->HasUVNodes()) {
                mesh.uv.push_back(
                    {triangulation->UVNode(a).XY(), triangulation->UVNode(b).XY(), triangulation->UVNode(c).XY()});
            }
        }
    }
    return mesh;
}

/// The open borders of a mesh, each a closed chain of nodes with the mesh on its left. Empty when the
/// mesh is not a sheet that can lie flat: it is closed, goes around like a ring, or branches.
std::vector<std::vector<int>> BordersOf(const Mesh& mesh) {
    std::map<std::pair<int, int>, int> sides;
    for (const auto& triangle : mesh.triangles) {
        for (int k = 0; k < 3; ++k) {
            if (++sides[{triangle[k], triangle[(k + 1) % 3]}] > 1) {
                return {};
            }
        }
    }
    std::map<int, int> next;
    int nodes = 0, previous = -1;
    for (const auto& [side, count] : sides) {
        nodes += side.first != previous ? 1 : 0;
        previous = side.first;
        if (!sides.contains({side.second, side.first}) && !next.emplace(side.first, side.second).second) {
            return {};
        }
    }
    const int edges = static_cast<int>(sides.size() + next.size()) / 2;
    std::vector<std::vector<int>> borders;
    while (!next.empty()) {
        std::vector<int> chain{next.begin()->first};
        for (auto step = next.begin(); step != next.end(); step = next.find(chain.back())) {
            chain.push_back(step->second);
            next.erase(step);
        }
        if (chain.back() != chain.front()) {
            return {};
        }
        chain.pop_back();
        borders.push_back(std::move(chain));
    }
    // Euler's rule for a sheet with holes and no handles.
    if (nodes - edges + static_cast<int>(mesh.triangles.size()) != 2 - static_cast<int>(borders.size())) {
        return {};
    }
    return borders;
}

/// Solves A x = b by conjugate gradients, from the `x` that is given.
template <typename Apply>
void Solve(const Apply& apply, const std::vector<double>& b, const std::vector<double>& diagonal,
           std::vector<double>& x, double accuracy, int most) {
    const std::size_t n = x.size();
    std::vector<double> r(n), z(n), p(n), q(n);
    apply(x, q);
    double rz = 0.0, start = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        r[i] = b[i] - q[i];
        p[i] = z[i] = r[i] / diagonal[i];
        rz += r[i] * z[i];
        start += r[i] * r[i];
    }
    for (int round = 0; round < most && rz > 0.0; ++round) {
        apply(p, q);
        double pq = 0.0;
        for (std::size_t i = 0; i < n; ++i) {
            pq += p[i] * q[i];
        }
        if (pq <= 0.0) {
            return;
        }
        const double alpha = rz / pq;
        double next = 0.0, left = 0.0;
        for (std::size_t i = 0; i < n; ++i) {
            x[i] += alpha * p[i];
            r[i] -= alpha * q[i];
            z[i] = r[i] / diagonal[i];
            next += r[i] * z[i];
            left += r[i] * r[i];
        }
        if (left < accuracy * accuracy * start) {
            return;
        }
        for (std::size_t i = 0; i < n; ++i) {
            p[i] = z[i] + next / rz * p[i];
        }
        rz = next;
    }
}

/// Lays a mesh out flat: first so that angles stay (least squares conformal map), then, from there, so
/// that lengths stay as far as they can (as rigid as possible). Gives X and Y of every node in turn.
std::vector<double> Flattened(const Mesh& mesh, const std::vector<std::vector<int>>& borders) {
    struct Side {
        std::size_t i, j; // Where X of its two nodes is. Y comes next
        double weight;    // Half the cotangent of the angle opposite
        P2 rest;          // From j to i in the triangle by itself, flat
    };
    const std::size_t n = 2 * mesh.at.size();
    const std::size_t count = mesh.triangles.size();
    std::vector<Side> corners; // Three for every triangle
    std::map<std::pair<int, int>, double> joined;
    double area = 0.0;
    for (const auto& nodes : mesh.triangles) {
        const gp_Vec ab(mesh.at[nodes[0]], mesh.at[nodes[1]]);
        const gp_Vec ac(mesh.at[nodes[0]], mesh.at[nodes[2]]);
        const double base = std::max(ab.Magnitude(), 1.0e-300);
        const P2 rest[3] = {P2(0.0, 0.0), P2(base, 0.0), P2(ab.Dot(ac) / base, ab.Crossed(ac).Magnitude() / base)};
        area += 0.5 * ab.Crossed(ac).Magnitude();
        for (int k = 0; k < 3; ++k) {
            const int i = (k + 1) % 3;
            const int j = (k + 2) % 3;
            const P2 one = rest[i] - rest[k];
            const P2 other = rest[j] - rest[k];
            const double weight =
                0.5 * one.Dot(other) / std::max(one.Crossed(other), 1.0e-9 * one.Modulus() * other.Modulus());
            corners.push_back({2 * static_cast<std::size_t>(nodes[i]), 2 * static_cast<std::size_t>(nodes[j]), weight,
                               rest[i] - rest[j]});
            joined[{nodes[i], nodes[j]}] += weight;
            joined[{nodes[j], nodes[i]}] += weight;
        }
    }
    // Row by row: beside every node, where X of each neighbor is and the weight of the edge to it.
    std::vector<std::pair<std::size_t, double>> beside;
    std::vector<std::size_t> rows(mesh.at.size() + 1, 0);
    std::vector<double> diagonal(n, 0.0);
    for (const auto& [ends, weight] : joined) {
        beside.emplace_back(2 * static_cast<std::size_t>(ends.second), weight);
        rows[static_cast<std::size_t>(ends.first) + 1] = beside.size();
        diagonal[2 * static_cast<std::size_t>(ends.first)] += weight;
    }
    for (std::size_t row = 0; row < mesh.at.size(); ++row) {
        rows[row + 1] = std::max(rows[row + 1], rows[row]);
        diagonal[2 * row] = diagonal[2 * row + 1] = std::max(diagonal[2 * row], 1.0e-9);
    }
    const auto laplace = [&](const std::vector<double>& x, std::vector<double>& out) {
        for (std::size_t row = 0; row < mesh.at.size(); ++row) {
            double dx = 0.0, dy = 0.0;
            for (std::size_t k = rows[row]; k < rows[row + 1]; ++k) {
                dx += beside[k].second * (x[2 * row] - x[beside[k].first]);
                dy += beside[k].second * (x[2 * row + 1] - x[beside[k].first + 1]);
            }
            out[2 * row] = dx;
            out[2 * row + 1] = dy;
        }
    };
    const auto signedArea = [&](const std::vector<double>& x, std::size_t t) {
        const Side& one = corners[3 * t + 2];   // From the first node to the second
        const Side& other = corners[3 * t + 1]; // From the third to the first
        return 0.5 * ((x[one.j] - x[one.i]) * (x[other.i + 1] - x[other.j + 1]) -
                      (x[other.i] - x[other.j]) * (x[one.j + 1] - x[one.i + 1]));
    };
    const auto flipped = [&](const std::vector<double>& x) {
        int found = 0;
        for (std::size_t t = 0; t < count; ++t) {
            found += signedArea(x, t) <= 0.0 ? 1 : 0;
        }
        return found;
    };

    // Angles: the energy of the stretch minus the area is least for a map that keeps angles. Two nodes
    // far apart on the border hold the map in place.
    int pinA = borders[0][0];
    int pinB = pinA;
    for (int pass = 0; pass < 2; ++pass) {
        std::swap(pinA, pinB);
        for (const auto& border : borders) {
            for (const int node : border) {
                if (mesh.at[node].Distance(mesh.at[pinA]) > mesh.at[pinB].Distance(mesh.at[pinA])) {
                    pinB = node;
                }
            }
        }
    }
    std::vector<double> flat(n, 0.0);
    flat[2 * pinB] = mesh.at[pinA].Distance(mesh.at[pinB]);
    const auto conformal = [&](const std::vector<double>& x, std::vector<double>& out) {
        laplace(x, out);
        for (const auto& border : borders) {
            for (std::size_t k = 0; k < border.size(); ++k) {
                const std::size_t i = 2 * static_cast<std::size_t>(border[k]);
                const std::size_t j = 2 * static_cast<std::size_t>(border[(k + 1) % border.size()]);
                out[i] -= 0.5 * x[j + 1];
                out[j + 1] -= 0.5 * x[i];
                out[j] += 0.5 * x[i + 1];
                out[i + 1] += 0.5 * x[j];
            }
        }
        out[2 * pinA] = out[2 * pinA + 1] = out[2 * pinB] = out[2 * pinB + 1] = 0.0;
    };
    Solve(conformal, std::vector<double>(n, 0.0), diagonal, flat, 1.0e-8, 20000);
    double flatArea = 0.0;
    for (std::size_t t = 0; t < count; ++t) {
        flatArea += signedArea(flat, t);
    }
    const double scale = std::sqrt(area / std::max(std::abs(flatArea), 1.0e-300));
    for (std::size_t i = 0; i < n; i += 2) {
        flat[i] *= scale;
        flat[i + 1] *= flatArea < 0.0 ? -scale : scale;
    }

    // Lengths: every triangle turns to where it fits best, then the nodes move to where the turned
    // triangles want them, and so on.
    std::vector<double> rigid = flat;
    std::vector<double> wanted(n);
    const int allowed = flipped(flat);
    for (int round = 0; round < kRounds; ++round) {
        std::fill(wanted.begin(), wanted.end(), 0.0);
        for (std::size_t t = 0; t < count; ++t) {
            double sine = 0.0, cosine = 0.0;
            for (std::size_t k = 3 * t; k < 3 * t + 3; ++k) {
                const Side& side = corners[k];
                const P2 now(rigid[side.i] - rigid[side.j], rigid[side.i + 1] - rigid[side.j + 1]);
                sine += side.weight * side.rest.Crossed(now);
                cosine += side.weight * side.rest.Dot(now);
            }
            const double angle = std::atan2(sine, cosine);
            for (std::size_t k = 3 * t; k < 3 * t + 3; ++k) {
                const Side& side = corners[k];
                const P2 pull = Turned(side.rest, angle) * side.weight;
                wanted[side.i] += pull.X();
                wanted[side.j] -= pull.X();
                wanted[side.i + 1] += pull.Y();
                wanted[side.j + 1] -= pull.Y();
            }
        }
        Solve(laplace, wanted, diagonal, rigid, 1.0e-3, kSteps);
        // A sheet that has to get shorter along its border starts to fold there. Stop before that.
        if (flipped(rigid) > allowed) {
            break;
        }
        flat = rigid;
    }
    return flat;
}

/// A closed chain of flat points as border lines, cut where it has a corner.
Loop LoopOf(const std::vector<P2>& chain) {
    const std::size_t n = chain.size();
    std::vector<std::size_t> corners;
    for (std::size_t i = 0; i < n; ++i) {
        const P2 in = chain[i] - chain[(i + n - 1) % n];
        const P2 out = chain[(i + 1) % n] - chain[i];
        if (std::abs(std::atan2(in.Crossed(out), in.Dot(out))) > kCorner) {
            corners.push_back(i);
        }
    }
    if (corners.empty()) {
        corners.push_back(0);
    }
    Loop loop;
    for (std::size_t c = 0; c < corners.size(); ++c) {
        const std::size_t end = c + 1 < corners.size() ? corners[c + 1] : corners[0] + n;
        Line line;
        for (std::size_t i = corners[c]; i <= end; ++i) {
            line.push_back(chain[i % n]);
        }
        loop.push_back(std::move(line));
    }
    return loop;
}

/// The mesh of the faces laid out flat, as one piece. Empty when the faces go all the way around.
/// `middle` gets the center of the first face and `along` the direction of its U there.
Piece FlatMesh(const std::vector<TopoDS_Face>& faces, double size, Unwrapped& result, P2& middle, P2& along) {
    const Mesh mesh = MeshOf(faces, size);
    const auto borders = BordersOf(mesh);
    if (borders.empty()) {
        return {};
    }
    const std::vector<double> flat = Flattened(mesh, borders);
    const auto at = [&](int node) { return P2(flat[2 * node], flat[2 * node + 1]); };
    double area = 0.0;
    along = P2(0.0, 0.0);
    for (std::size_t t = 0; t < mesh.triangles.size(); ++t) {
        const auto& [a, b, c] = mesh.triangles[t];
        for (const auto& [i, j] : {std::pair(a, b), std::pair(b, c), std::pair(c, a)}) {
            const double change = (at(i) - at(j)).Modulus() / mesh.at[i].Distance(mesh.at[j]) - 1.0;
            result.largestStretch = std::max(result.largestStretch, std::abs(change));
        }
        if (t < mesh.uv.size()) {
            const double part = (at(b) - at(a)).Crossed(at(c) - at(a));
            area += part;
            middle += (at(a) + at(b) + at(c)) * (part / 3.0);
            const P2 one = mesh.uv[t][1] - mesh.uv[t][0];
            const P2 other = mesh.uv[t][2] - mesh.uv[t][0];
            along +=
                ((at(b) - at(a)) * other.Y() - (at(c) - at(a)) * one.Y()) * (one.Crossed(other) < 0.0 ? -1.0 : 1.0);
        }
    }
    middle = area > 0.0 ? middle / area : at(mesh.triangles[0][0]);
    Piece piece;
    for (const auto& border : borders) {
        std::vector<P2> chain;
        for (const int node : border) {
            chain.push_back(at(node));
        }
        piece.push_back(LoopOf(chain));
    }
    return piece;
}

} // namespace

Result<Unwrapped> UnwrapFaces(const Shape& body, const std::vector<int>& indices, const Plane3& place) {
    return Guarded("The faces could not be laid flat", [&]() -> Out {
        const ShapeMap all = SubShapes(UnwrapShape(body), TopAbs_FACE);
        std::vector<TopoDS_Face> faces;
        Bnd_Box box;
        Unwrapped result;
        for (const int index : indices) {
            if (index < 0 || index >= all.Extent()) {
                return Out::Failure("A face is missing");
            }
            const TopoDS_Face face = TopoDS::Face(all(index + 1));
            if (std::none_of(faces.begin(), faces.end(), [&](const TopoDS_Face& f) { return f.IsSame(face); })) {
                faces.push_back(face);
                BRepBndLib::AddOptimal(face, box, false);
                result.sourceArea += SurfaceProperties(face).Mass();
            }
        }
        if (faces.empty()) {
            return Out::Failure("Select at least one face");
        }
        const double size = std::sqrt(box.SquareExtent());
        const double tolerance = 1.0e-6 * size;

        // Face by face, each beside one that has its place already. A ring of faces stays open where
        // it would close, because the last face is put beside one neighbor only.
        ShapeMap edges;
        std::vector<std::vector<std::size_t>> owners;
        std::vector<Layout> lays;
        for (std::size_t i = 0; i < faces.size(); ++i) {
            lays.push_back(LayoutOf(faces[i]));
            for (TopExp_Explorer edge(faces[i], TopAbs_EDGE); edge.More(); edge.Next()) {
                const std::size_t at = static_cast<std::size_t>(edges.Add(edge.Current())) - 1;
                owners.resize(std::max(owners.size(), at + 1));
                if (owners[at].empty() || owners[at].back() != i) {
                    owners[at].push_back(i);
                }
            }
        }
        std::vector<char> placed(faces.size(), 0);
        std::queue<std::size_t> waiting({0});
        placed[0] = 1;
        bool isExact = lays[0].Exact();
        for (; !waiting.empty(); waiting.pop()) {
            const std::size_t a = waiting.front();
            for (TopExp_Explorer edge(faces[a], TopAbs_EDGE); edge.More(); edge.Next()) {
                for (const std::size_t b : owners[static_cast<std::size_t>(edges.FindIndex(edge.Current())) - 1]) {
                    if (!placed[b]) {
                        placed[b] = 1;
                        waiting.push(b);
                        isExact = isExact && PutBeside(edge.Current(), faces[a], lays[a], faces[b], lays[b], tolerance);
                    }
                }
            }
        }
        if (std::count(placed.begin(), placed.end(), 1) != static_cast<std::ptrdiff_t>(faces.size())) {
            return Out::Failure("The faces must meet along shared edges");
        }

        std::vector<Piece> pieces;
        P2 middle(0.0, 0.0);
        P2 along(1.0, 0.0); // Where U of the first face points in the flat faces
        for (std::size_t i = 0; isExact && i < faces.size(); ++i) {
            pieces.push_back(LaidOut(faces[i], lays[i], 100.0 * tolerance));
            isExact = !pieces.back().empty();
        }
        if (isExact) {
            double area = 0.0;
            for (const Loop& loop : pieces[0]) {
                area += AreaOf(loop, &middle);
            }
            middle /= area;
            const gp_Pnt2d uv = MiddleOf(faces[0]);
            along = lays[0].At(uv.Translated(gp_Vec2d(1.0e-3, 0.0))) - lays[0].At(uv);
        } else {
            pieces.assign(1, FlatMesh(faces, size, result, middle, along));
            if (pieces[0].empty()) {
                return Out::Failure("The faces go all the way around. Leave some out, so that they can be laid flat");
            }
        }
        const char* overlap = "The faces would lie on top of each other when laid flat. Choose fewer faces";
        if (Crossing(pieces, 10.0 * tolerance)) {
            return Out::Failure(overlap);
        }

        const double turn = along.Modulus() > 0.0 ? -std::atan2(along.Y(), along.X()) : 0.0;
        const gp_Dir normal = ToDirection(place.normal);
        const gp_Vec x = ToVector(place.xDir);
        const gp_Ax2 frame = x.Magnitude() > 0.0 && x.CrossMagnitude(normal) > 1.0e-9 * x.Magnitude()
                                 ? gp_Ax2(ToPoint(place.origin), normal, gp_Dir(x))
                                 : gp_Ax2(ToPoint(place.origin), normal);
        BRepBuilderAPI_Sewing sewing(std::max(tolerance, 1.0e-6));
        TopoDS_Shape flat;
        for (Piece& piece : pieces) {
            for (Loop& loop : piece) {
                for (Line& line : loop) {
                    for (P2& p : line) {
                        p = Turned(p - middle, turn);
                    }
                }
            }
            flat = FlatFace(piece, frame, isExact ? kExact : kSmooth);
            if (flat.IsNull()) {
                return Out::Failure("The border of the flat faces could not be drawn");
            }
            sewing.Add(flat);
        }
        if (pieces.size() > 1) {
            sewing.Perform();
            flat = sewing.SewedShape();
        }
        if (flat.IsNull() || !BRepCheck_Analyzer(flat, true).IsValid()) {
            return Out::Failure(overlap);
        }
        result.area = SurfaceProperties(flat).Mass();
        result.shape = WrapShape(flat);
        return Out::Success(result);
    });
}

} // namespace spark3d::kernel
