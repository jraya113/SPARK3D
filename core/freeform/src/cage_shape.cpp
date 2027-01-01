#include "spark3d/freeform/cage.hpp"
#include "spark3d/kernel/occt_shape.hpp"
#include "subdivision.hpp"

#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <BRepLib.hxx>
#include <BRep_Builder.hxx>
#include <ElSLib.hxx>
#include <GProp_GProps.hxx>
#include <Geom2d_BSplineCurve.hxx>
#include <Geom2d_Line.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Geom_BSplineSurface.hxx>
#include <Geom_Plane.hxx>
#include <Precision.hxx>
#include <Standard_Failure.hxx>
#include <NCollection_Array1.hxx>
#include <NCollection_Array2.hxx>
#include <NCollection_IndexedMap.hxx>
#include <TopExp.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Solid.hxx>
#include <TopoDS_Vertex.hxx>
#include <TopoDS_Wire.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <numbers>

namespace spark3d::freeform {

namespace {

constexpr double kTolerance = 1.0e-6;

gp_Pnt ToPoint(const kernel::Vec3& p) {
    return {p.x, p.y, p.z};
}

/// The knots of a single patch, which turn a Bézier into a B-spline that every program can read.
struct Knots {
    NCollection_Array1<double> at{1, 2};
    NCollection_Array1<int> times{1, 2};

    explicit Knots(int degree) {
        at(1) = 0.0;
        at(2) = 1.0;
        times(1) = times(2) = degree + 1;
    }
};

Handle(Geom_BSplineSurface) SurfaceOf(const Patch& patch) {
    const int count = patch.degree + 1;
    NCollection_Array2<gp_Pnt> poles(1, count, 1, count);
    for (int i = 0; i < count; ++i) {
        for (int j = 0; j < count; ++j) {
            poles(i + 1, j + 1) = ToPoint(patch.p[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)]);
        }
    }
    const Knots knots(patch.degree);
    return new Geom_BSplineSurface(poles, knots.at, knots.at, knots.times, knots.times, patch.degree, patch.degree);
}

/// The plane that a patch lies in, or null when it is not flat. As a plane, other commands know it
/// as a flat face to sketch on or to drill into.
Handle(Geom_Plane) PlaneOf(const Patch& patch) {
    constexpr double kFlat = 1.0e-8;
    const auto normal = Cross(Minus(patch.Corner(2), patch.Corner(0)), Minus(patch.Corner(3), patch.Corner(1)));
    const auto along = Minus(patch.Corner(1), patch.Corner(0));
    const double size = std::sqrt(Dot(normal, normal));
    if (size < Precision::Confusion() || Dot(along, along) < Precision::SquareConfusion()) {
        return {};
    }
    for (std::size_t i = 0; i <= static_cast<std::size_t>(patch.degree); ++i) {
        for (std::size_t j = 0; j <= static_cast<std::size_t>(patch.degree); ++j) {
            if (std::abs(Dot(Minus(patch.p[i][j], patch.Corner(0)), normal)) > kFlat * size) {
                return {};
            }
        }
    }
    return new Geom_Plane(gp_Ax3(ToPoint(patch.Corner(0)), gp_Dir(normal.x, normal.y, normal.z), gp_Dir(along.x, along.y, along.z)));
}

/// True when the surface has places where not four faces meet, which a finer cage makes smaller.
bool NeedsFinerCage(const Cage& cage) {
    if (std::any_of(cage.faces.begin(), cage.faces.end(), [](const auto& f) { return f.size() != 4; })) {
        return true;
    }
    const Net net(cage);
    for (int p = 0; p < static_cast<int>(cage.points.size()); ++p) {
        const auto faces = net.FacesAt(p).size();
        if (net.SharpCount(p) == 0 ? faces != 4 : (net.SharpCount(p) == 1 || (net.EdgesAt(p).size() == faces && faces != 4))) {
            return true;
        }
    }
    return false;
}

/// Which way the surface faces, of length 1.
kernel::Vec3 NormalOn(const Patch& patch, double u, double v) {
    constexpr double kStep = 1.0e-4;
    const auto along = [&](double du, double dv) {
        return Minus(PointOn(patch, u + du, v + dv), PointOn(patch, u - du, v - dv));
    };
    const auto n = Cross(along(kStep, 0.0), along(0.0, kStep));
    return Times(1.0 / std::sqrt(Dot(n, n)), n);
}

} // namespace

double LargestKink(const Cage& given) {
    const Cage cage = NeedsFinerCage(given) ? Subdivide(given).cage : given;
    const auto patches = PatchesOf(cage);
    const Net net(cage);
    double least = 1.0; // Cosine
    for (const auto& edge : net.Edges()) {
        if (edge.sharp) {
            continue;
        }
        const auto normal = [&](int face, double t) {
            const auto& points = cage.faces[static_cast<std::size_t>(face)];
            constexpr std::array<std::array<double, 2>, 4> kCorners{{{0.0, 0.0}, {1.0, 0.0}, {1.0, 1.0}, {0.0, 1.0}}};
            const auto from = static_cast<std::size_t>(std::find(points.begin(), points.end(), edge.points[0]) - points.begin());
            const auto to = static_cast<std::size_t>(std::find(points.begin(), points.end(), edge.points[1]) - points.begin());
            return NormalOn(patches[static_cast<std::size_t>(face)], kCorners[from][0] + t * (kCorners[to][0] - kCorners[from][0]),
                            kCorners[from][1] + t * (kCorners[to][1] - kCorners[from][1]));
        };
        for (double t = 0.05; t < 1.0; t += 0.1) {
            least = std::min(least, Dot(normal(edge.faces[0], t), normal(edge.faces[1], t)));
        }
    }
    return std::acos(std::clamp(least, -1.0, 1.0)) * 180.0 / std::numbers::pi;
}

namespace {

/// Makes smooth faces from a cage
class CageShaping {
public:
    explicit CageShaping(const Cage& given) : given_(given) {}

    kernel::Result<CageShape> Run();

private:
    using Out = kernel::Result<CageShape>;

    /// Neighbors share their edges and corners, so nothing has to be sewn together.
    static TopoDS_Vertex VertexAt(int point, const kernel::Vec3& at, std::vector<TopoDS_Vertex>& vertices, const BRep_Builder& builder);
    std::string MakeFaces(const std::vector<Patch>& patches, const BRep_Builder& builder, std::map<CageEdge, TopoDS_Edge>& edges,
                          const Knots& knots, TopoDS_Shell& shell, std::vector<TopoDS_Vertex>& vertices);
    kernel::Result<CageShape> NameFaces(const TopoDS_Shape& shape, std::map<CageEdge, TopoDS_Edge>& edges);

    const Cage& given_;
    Cage cage_;
    std::vector<int> faceOf_;
    std::map<CageEdge, int> edgeOf_;
};

kernel::Result<CageShape> CageShaping::Run() {
    if (const auto problem = CheckCage(given_); !problem.empty()) {
        return Out::Failure(problem);
    }
    cage_ = given_;
    faceOf_ = std::vector<int>(cage_.faces.size());
    for (std::size_t f = 0; f < faceOf_.size(); ++f) {
        faceOf_[f] = static_cast<int>(f);
    }
    for (const auto& edge : EdgesOf(cage_)) {
        edgeOf_.emplace(edge, static_cast<int>(edgeOf_.size()));
    }
    if (NeedsFinerCage(cage_)) {
        auto finer = Subdivide(cage_);
        for (auto& f : finer.faceOf) {
            f = faceOf_[static_cast<std::size_t>(f)];
        }
        cage_ = std::move(finer.cage);
        faceOf_ = std::move(finer.faceOf);
        edgeOf_ = std::move(finer.edgeOf); // Edges were numbered in the order of EdgesOf.
    }

    try {
        const auto patches = PatchesOf(cage_);
        const Knots knots(4);
        BRep_Builder builder;
        TopoDS_Shell shell;
        builder.MakeShell(shell);
        std::vector<TopoDS_Vertex> vertices(cage_.points.size());
        std::map<CageEdge, TopoDS_Edge> edges;

        if (const std::string problem = MakeFaces(patches, builder, edges, knots, shell, vertices); !problem.empty()) {
            return Out::Failure(problem);
        }

        TopoDS_Shape shape = shell;
        if (IsClosed(given_)) {
            shell.Closed(true);
            TopoDS_Solid solid;
            builder.MakeSolid(solid);
            builder.Add(solid, shell);
            GProp_GProps volume;
            BRepGProp::VolumeProperties(solid, volume);
            if (volume.Mass() < Precision::Confusion()) {
                return Out::Failure("The form would be turned inside out");
            }
            shape = solid;
        }
        for (const auto& [ends, edge] : edges) {
            BRepLib::SameParameter(edge, kTolerance);
        }
        if (!BRepCheck_Analyzer(shape).IsValid()) {
            return Out::Failure("The form cannot be made into a body. Two of its edges may cross");
        }

        return NameFaces(shape, edges);
    } catch (const Standard_Failure& failure) {
        return Out::Failure(std::string("The form cannot be made into a body: ") + failure.what());
    }
}

TopoDS_Vertex CageShaping::VertexAt(int point, const kernel::Vec3& at, std::vector<TopoDS_Vertex>& vertices, const BRep_Builder& builder) {
    auto& vertex = vertices[static_cast<std::size_t>(point)];
    if (vertex.IsNull()) {
        builder.MakeVertex(vertex, ToPoint(at), kTolerance);
    }
    return vertex;
}

std::string CageShaping::MakeFaces(const std::vector<Patch>& patches, const BRep_Builder& builder,
                                   std::map<CageEdge, TopoDS_Edge>& edges, const Knots& knots, TopoDS_Shell& shell,
                                   std::vector<TopoDS_Vertex>& vertices) {
    for (std::size_t f = 0; f < patches.size(); ++f) {
        const auto& sides = patches[f].sides;
        const auto& corners = cage_.faces[f];
        TopoDS_Face face;
        const auto plane = PlaneOf(patches[f]);
        if (plane.IsNull()) {
            builder.MakeFace(face, SurfaceOf(patches[f]), kTolerance);
        } else {
            builder.MakeFace(face, plane, kTolerance);
        }
        TopoDS_Wire wire;
        builder.MakeWire(wire);
        const std::array<gp_Pnt2d, 4> places{gp_Pnt2d(0.0, 0.0), gp_Pnt2d(1.0, 0.0), gp_Pnt2d(1.0, 1.0), gp_Pnt2d(0.0, 1.0)};
        for (std::size_t s = 0; s < 4; ++s) {
            const int from = corners[s];
            const int to = corners[(s + 1) % 4];
            const bool forward = from < to; // Edges run from the smaller number to the larger one.
            auto& edge = edges[EdgeOf(from, to)];
            if (edge.IsNull()) {
                NCollection_Array1<gp_Pnt> poles(1, 5);
                for (std::size_t i = 0; i < 5; ++i) {
                    poles(static_cast<int>(i) + 1) = ToPoint(sides[s][forward ? i : 4 - i]);
                }
                if (poles(1).Distance(poles(5)) < Precision::Confusion() && poles(1).Distance(poles(2)) < Precision::Confusion()) {
                    return "Two points of the form would lie at the same place";
                }
                builder.MakeEdge(edge, new Geom_BSplineCurve(poles, knots.at, knots.times, 4), kTolerance);
                TopoDS_Vertex first = VertexAt(from, sides[s][0], vertices, builder);
                TopoDS_Vertex last = VertexAt(to, sides[s][4], vertices, builder);
                if (!forward) {
                    std::swap(first, last);
                }
                builder.Add(edge, first.Oriented(TopAbs_FORWARD));
                builder.Add(edge, last.Oriented(TopAbs_REVERSED));
                builder.Range(edge, 0.0, 1.0);
            }
            const gp_Pnt2d& start = places[forward ? s : (s + 1) % 4];
            const gp_Pnt2d& end = places[forward ? (s + 1) % 4 : s];
            if (plane.IsNull()) {
                builder.UpdateEdge(edge, new Geom2d_Line(start, gp_Dir2d(gp_Vec2d(start, end))), face, kTolerance);
            } else {
                NCollection_Array1<gp_Pnt2d> flat(1, 5);
                for (std::size_t i = 0; i < 5; ++i) {
                    double u = 0.0;
                    double v = 0.0;
                    ElSLib::Parameters(plane->Pln(), ToPoint(sides[s][forward ? i : 4 - i]), u, v);
                    flat(static_cast<int>(i) + 1) = gp_Pnt2d(u, v);
                }
                builder.UpdateEdge(edge, new Geom2d_BSplineCurve(flat, knots.at, knots.times, 4), face, kTolerance);
            }
            builder.Range(edge, face, 0.0, 1.0);
            builder.Add(wire, edge.Oriented(forward ? TopAbs_FORWARD : TopAbs_REVERSED));
        }
        wire.Closed(true);
        builder.Add(face, wire);
        builder.Add(shell, face);
    }
    return {};
}

kernel::Result<CageShape> CageShaping::NameFaces(const TopoDS_Shape& shape, std::map<CageEdge, TopoDS_Edge>& edges) {
    CageShape out;
    NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher> order;
    TopExp::MapShapes(shape, TopAbs_EDGE, order);
    out.edges.assign(static_cast<std::size_t>(order.Extent()), -1);
    out.edgeFaces.assign(out.edges.size(), -1);
    for (std::size_t f = 0; f < cage_.faces.size(); ++f) {
        for (std::size_t s = 0; s < 4; ++s) {
            const auto& edge = edges.at(EdgeOf(cage_.faces[f][s], cage_.faces[f][(s + 1) % 4]));
            out.edgeFaces[static_cast<std::size_t>(order.FindIndex(edge)) - 1] = faceOf_[f];
        }
    }
    out.faces = std::move(faceOf_);
    for (const auto& [ends, edge] : edges) {
        if (const auto old = edgeOf_.find(ends); old != edgeOf_.end()) {
            out.edges[static_cast<std::size_t>(order.FindIndex(edge)) - 1] = old->second;
        }
    }
    out.shape = kernel::FromOcctShape(shape);
    return Out::Success(std::move(out));
}

} // namespace

kernel::Result<CageShape> ShapeOf(const Cage& given) {
    return CageShaping(given).Run();
}

} // namespace spark3d::freeform
