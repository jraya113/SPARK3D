#include "spark3d/kernel/related_items.hpp"

#include "occt_helpers.hpp"
#include "spark3d/kernel/edit_faces.hpp"
#include "spark3d/kernel/measure.hpp"
#include "spark3d/kernel/mesh_shape.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepGProp.hxx>
#include <BRep_Tool.hxx>
#include <GProp_GProps.hxx>
#include <Geom2d_Curve.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Vertex.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Cone.hxx>
#include <gp_Mat.hxx>
#include <gp_Pnt2d.hxx>
#include <gp_Sphere.hxx>
#include <gp_Torus.hxx>
#include <math_Jacobi.hxx>
#include <math_Matrix.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <set>
#include <utility>

namespace spark3d::kernel {

namespace {

constexpr double kSmooth = 0.0175; // About one degree
constexpr double kSameSize = 1.0e-5;

bool IsClose(double a, double b, double tolerance = kSameSize) {
    return std::abs(a - b) <= tolerance * std::max({1.0e-9, std::abs(a), std::abs(b)});
}

std::vector<int> Sorted(const std::set<int>& found) {
    return {found.begin(), found.end()};
}

/// How two faces meet at an edge.
enum class Corner { Smooth,
                    Inward,   // As between the bottom and a wall of a pocket
                    Outward };

struct Neighbor {
    int face = -1;
    Corner corner = Corner::Outward;
};

/// The outside direction of a face in the middle of one of its edges.
std::optional<gp_Vec> NormalAt(const TopoDS_Face& face, const TopoDS_Edge& edge) {
    double first = 0.0;
    double last = 0.0;
    const occ::handle<Geom2d_Curve> onFace = BRep_Tool::CurveOnSurface(edge, face, first, last);
    if (onFace.IsNull()) {
        return std::nullopt;
    }
    const gp_Pnt2d at = onFace->Value(0.5 * (first + last));
    gp_Pnt point;
    gp_Vec alongU;
    gp_Vec alongV;
    BRepAdaptor_Surface(face).D1(at.X(), at.Y(), point, alongU, alongV);
    gp_Vec normal = alongU.Crossed(alongV);
    if (normal.Magnitude() < 1.0e-12) {
        return std::nullopt; // At the tip of a cone
    }
    normal.Normalize();
    return face.Orientation() == TopAbs_REVERSED ? normal.Reversed() : normal;
}

/// The direction in which `face` is walked around at the middle of this edge, inside on the left.
std::optional<gp_Vec> DirectionAt(const TopoDS_Edge& edge) {
    const BRepAdaptor_Curve curve(edge);
    gp_Pnt point;
    gp_Vec along;
    curve.D1(0.5 * (curve.FirstParameter() + curve.LastParameter()), point, along);
    if (along.Magnitude() < 1.0e-12) {
        return std::nullopt;
    }
    along.Normalize();
    return edge.Orientation() == TopAbs_REVERSED ? along.Reversed() : along;
}

Corner CornerBetween(const TopoDS_Face& face, const TopoDS_Edge& edge, const TopoDS_Face& other) {
    const auto normal = NormalAt(face, edge);
    const auto otherNormal = NormalAt(other, edge);
    const auto along = DirectionAt(edge);
    if (!normal || !otherNormal || !along) {
        return Corner::Outward;
    }
    if (normal->Angle(*otherNormal) < kSmooth) {
        return Corner::Smooth;
    }
    // From the edge into the other face
    const gp_Vec inside = along->Reversed().Crossed(*otherNormal).Reversed();
    return inside.Dot(*normal) > 0.0 ? Corner::Inward : Corner::Outward;
}

/// The faces and edges of a body and how they hang together.
class Topology {
public:
    explicit Topology(const Shape& body) {
        if (!body || IsMesh(body)) {
            return;
        }
        const auto& shape = UnwrapShape(body);
        faces_ = SubShapes(shape, TopAbs_FACE);
        edges_ = SubShapes(shape, TopAbs_EDGE);
        facesAt_.resize(static_cast<std::size_t>(edges_.Extent()));
        for (int i = 0; i < FaceCount(); ++i) {
            for (TopExp_Explorer at(Face(i), TopAbs_EDGE); at.More(); at.Next()) {
                auto& owners = facesAt_[static_cast<std::size_t>(IndexOf(at.Current()))];
                if (std::find(owners.begin(), owners.end(), i) == owners.end()) {
                    owners.push_back(i);
                }
            }
        }
    }

    [[nodiscard]] int FaceCount() const { return faces_.Extent(); }
    [[nodiscard]] int EdgeCount() const { return edges_.Extent(); }
    [[nodiscard]] bool HasFace(int i) const { return i >= 0 && i < FaceCount(); }
    [[nodiscard]] bool HasEdge(int i) const { return i >= 0 && i < EdgeCount(); }
    [[nodiscard]] TopoDS_Face Face(int i) const { return TopoDS::Face(faces_.FindKey(i + 1)); }
    [[nodiscard]] TopoDS_Edge Edge(int i) const { return TopoDS::Edge(edges_.FindKey(i + 1)); }
    [[nodiscard]] int IndexOf(const TopoDS_Shape& edge) const { return edges_.FindIndex(edge) - 1; }
    [[nodiscard]] const std::vector<int>& FacesAt(int edge) const { return facesAt_[static_cast<std::size_t>(edge)]; }

    /// A line where a round face meets itself, which is no edge that the user sees.
    [[nodiscard]] bool IsSeam(int edge) const {
        const auto& owners = FacesAt(edge);
        return owners.size() == 1 && BRep_Tool::IsClosed(Edge(edge), Face(owners.front()));
    }

    [[nodiscard]] std::vector<Neighbor> Neighbors(int face) const {
        std::vector<Neighbor> out;
        const TopoDS_Face own = Face(face);
        for (TopExp_Explorer at(own, TopAbs_EDGE); at.More(); at.Next()) {
            const TopoDS_Edge edge = TopoDS::Edge(at.Current());
            if (BRep_Tool::Degenerated(edge)) {
                continue;
            }
            for (const int other : FacesAt(IndexOf(edge))) {
                if (other != face) {
                    out.push_back({other, CornerBetween(own, edge, Face(other))});
                }
            }
        }
        return out;
    }

    /// Every face that can be reached from this one over neighbors that `goesOn` allows.
    template <typename GoesOn>
    [[nodiscard]] std::vector<int> Spread(int face, const GoesOn& goesOn) const {
        std::set<int> found{face};
        std::vector<int> open{face};
        while (!open.empty()) {
            const int from = open.back();
            open.pop_back();
            for (const auto& next : Neighbors(from)) {
                if (goesOn(from, next) && found.insert(next.face).second) {
                    open.push_back(next.face);
                }
            }
        }
        return Sorted(found);
    }

private:
    ShapeMap faces_;
    ShapeMap edges_;
    std::vector<std::vector<int>> facesAt_; // Of each edge
};

/// Runs a rule. A shape that the kernel cannot work with has no related items.
template <typename Rule>
auto Apply(const Rule& rule) -> decltype(rule()) {
    try {
        return rule();
    } catch (const Standard_Failure&) {
        return {};
    }
}

struct EdgeEnd {
    TopoDS_Vertex corner;
    gp_Vec away; // From the corner into the edge
};

std::vector<EdgeEnd> EndsOf(const TopoDS_Edge& edge) {
    std::vector<EdgeEnd> out;
    if (BRep_Tool::Degenerated(edge)) {
        return out;
    }
    const BRepAdaptor_Curve curve(edge);
    const TopoDS_Edge forward = TopoDS::Edge(edge.Oriented(TopAbs_FORWARD));
    for (const bool atStart : {true, false}) {
        const TopoDS_Vertex corner = atStart ? TopExp::FirstVertex(forward) : TopExp::LastVertex(forward);
        gp_Pnt point;
        gp_Vec along;
        curve.D1(atStart ? curve.FirstParameter() : curve.LastParameter(), point, along);
        if (!corner.IsNull() && along.Magnitude() > 1.0e-12) {
            along.Normalize();
            out.push_back({corner, atStart ? along : along.Reversed()});
        }
    }
    return out;
}

struct SizeOfFace {
    GeomAbs_SurfaceType type = GeomAbs_OtherSurface;
    bool isRound = false;
    bool isHollow = false; // The outside of the body lies on the side of the axis.
    double size = 0.0;     // The radius of a round face, or else the area
};

SizeOfFace SizeOf(const TopoDS_Face& face) {
    const BRepAdaptor_Surface surface(face);
    SizeOfFace out;
    out.type = surface.GetType();
    bool leftHanded = false;
    if (out.type == GeomAbs_Cylinder) {
        out.isRound = true;
        out.size = surface.Cylinder().Radius();
        leftHanded = !surface.Cylinder().Direct();
    } else if (out.type == GeomAbs_Sphere) {
        out.isRound = true;
        out.size = surface.Sphere().Radius();
        leftHanded = !surface.Sphere().Direct();
    } else if (out.type == GeomAbs_Torus) {
        out.isRound = true;
        out.size = surface.Torus().MinorRadius(); // Such as the radius of a fillet
        leftHanded = !surface.Torus().Direct();
    } else {
        GProp_GProps area;
        BRepGProp::SurfaceProperties(face, area);
        out.size = std::abs(area.Mass());
    }
    out.isHollow = out.isRound && (face.Orientation() == TopAbs_REVERSED) != leftHanded;
    return out;
}

/// The inertia around the main axes, smallest first. It does not depend on where the body lies.
std::array<double, 3> MainInertia(const BodyMass& mass) {
    math_Matrix around(1, 3, 1, 3);
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            around(i + 1, j + 1) = mass.inertia[static_cast<std::size_t>(i)][static_cast<std::size_t>(j)];
        }
    }
    const math_Jacobi solved(around);
    std::array<double, 3> out{solved.Value(1), solved.Value(2), solved.Value(3)};
    std::sort(out.begin(), out.end());
    return out;
}

/// What a face lies on, as far as relations between faces need it.
struct Place {
    SizeOfFace size;
    gp_Pnt at;     // On the plane or the axis, or the center of a ball
    gp_Vec way;    // Out of the body, or along the axis. Null for a ball and for other surfaces
    gp_Pnt middle; // Of the area
    double area = 0.0;
};

Place PlaceOf(const TopoDS_Face& face) {
    const BRepAdaptor_Surface surface(face);
    Place out;
    out.size = SizeOf(face);
    GProp_GProps area;
    BRepGProp::SurfaceProperties(face, area);
    out.area = std::abs(area.Mass());
    out.middle = area.CentreOfMass();
    out.at = out.middle;
    const auto along = [&](const gp_Ax1& axis) {
        out.at = axis.Location();
        out.way = gp_Vec(axis.Direction());
    };
    switch (out.size.type) {
    case GeomAbs_Plane: {
        const gp_Pln plane = surface.Plane();
        out.at = plane.Location();
        out.way = gp_Vec(plane.XAxis().Direction()).Crossed(gp_Vec(plane.YAxis().Direction()));
        if (face.Orientation() == TopAbs_REVERSED) {
            out.way.Reverse();
        }
        break;
    }
    case GeomAbs_Cylinder: along(surface.Cylinder().Axis()); break;
    case GeomAbs_Cone: along(surface.Cone().Axis()); break;
    case GeomAbs_Torus: along(surface.Torus().Axis()); break;
    case GeomAbs_Sphere: out.at = surface.Sphere().Location(); break;
    default: break;
    }
    return out;
}

bool HasAxis(const Place& place) {
    return place.size.type == GeomAbs_Cylinder || place.size.type == GeomAbs_Cone || place.size.type == GeomAbs_Torus;
}

bool AreRelated(const Place& a, const Place& b, unsigned relations) {
    constexpr double kAngle = 1.0e-4;
    constexpr double kDistance = 1.0e-4; // mm
    const bool flat = a.size.type == GeomAbs_Plane && b.size.type == GeomAbs_Plane;
    if (flat && (relations & kSamePlane) != 0U && a.way.Angle(b.way) < kAngle && std::abs(gp_Vec(a.at, b.at).Dot(a.way)) < kDistance) {
        return true;
    }
    if (flat && (relations & kParallelTo) != 0U && a.way.IsParallel(b.way, kAngle)) {
        return true;
    }
    if ((relations & kSameAxis) != 0U && HasAxis(a) && HasAxis(b) && a.way.IsParallel(b.way, kAngle) &&
        gp_Vec(a.at, b.at).Crossed(a.way).Magnitude() < kDistance) {
        return true;
    }
    return (relations & kSameRadius) != 0U && a.size.isRound && b.size.isRound && a.size.type == b.size.type &&
           a.size.isHollow == b.size.isHollow && std::abs(a.size.size - b.size.size) < kDistance;
}

} // namespace

std::vector<int> TangentEdges(const Shape& body, int edge) {
    return Apply([&]() -> std::vector<int> {
        const Topology all(body);
        if (!all.HasEdge(edge)) {
            return {};
        }
        std::vector<std::vector<EdgeEnd>> ends;
        for (int i = 0; i < all.EdgeCount(); ++i) {
            ends.push_back(EndsOf(all.Edge(i)));
        }
        std::set<int> found{edge};
        std::vector<int> open{edge};
        while (!open.empty()) {
            const auto from = static_cast<std::size_t>(open.back());
            open.pop_back();
            for (const auto& end : ends[from]) {
                for (std::size_t i = 0; i < ends.size(); ++i) {
                    const bool goesOn = i != from && std::any_of(ends[i].begin(), ends[i].end(), [&](const EdgeEnd& other) {
                        return other.corner.IsSame(end.corner) && other.away.Angle(end.away.Reversed()) < kSmooth;
                    });
                    if (goesOn && found.insert(static_cast<int>(i)).second) {
                        open.push_back(static_cast<int>(i));
                    }
                }
            }
        }
        return Sorted(found);
    });
}

std::vector<std::vector<int>> EdgeLoops(const Shape& body, int edge) {
    return Apply([&]() -> std::vector<std::vector<int>> {
        const Topology all(body);
        std::vector<std::vector<int>> out;
        if (!all.HasEdge(edge)) {
            return out;
        }
        for (const int face : all.FacesAt(edge)) {
            for (TopExp_Explorer wire(all.Face(face), TopAbs_WIRE); wire.More(); wire.Next()) {
                std::set<int> loop;
                for (TopExp_Explorer at(wire.Current(), TopAbs_EDGE); at.More(); at.Next()) {
                    if (!BRep_Tool::Degenerated(TopoDS::Edge(at.Current()))) {
                        loop.insert(all.IndexOf(at.Current()));
                    }
                }
                if (loop.contains(edge)) {
                    out.push_back(Sorted(loop));
                }
            }
        }
        return out;
    });
}

std::vector<std::vector<int>> EdgeChains(const Shape& body, int edge) {
    auto chains = EdgeLoops(body, edge);
    chains.insert(chains.begin(), TangentEdges(body, edge));
    std::vector<std::vector<int>> out;
    for (auto& chain : chains) {
        if (!chain.empty() && std::find(out.begin(), out.end(), chain) == out.end()) {
            out.push_back(std::move(chain));
        }
    }
    return out;
}

std::vector<int> SameSizeEdges(const Shape& body, int edge) {
    return Apply([&]() -> std::vector<int> {
        const Topology all(body);
        if (!all.HasEdge(edge)) {
            return {};
        }
        struct Size {
            GeomAbs_CurveType type;
            double value;
        };
        const auto sizeOf = [&all, edge](int i) -> std::optional<Size> {
            const TopoDS_Edge own = all.Edge(i);
            if (BRep_Tool::Degenerated(own) || (i != edge && all.IsSeam(i))) {
                return std::nullopt;
            }
            const BRepAdaptor_Curve curve(own);
            if (curve.GetType() == GeomAbs_Circle) {
                return Size{GeomAbs_Circle, curve.Circle().Radius()};
            }
            GProp_GProps length;
            BRepGProp::LinearProperties(own, length);
            return Size{curve.GetType(), length.Mass()};
        };
        const auto wanted = sizeOf(edge);
        std::vector<int> out;
        for (int i = 0; wanted && i < all.EdgeCount(); ++i) {
            if (const auto size = sizeOf(i); size && size->type == wanted->type && IsClose(size->value, wanted->value)) {
                out.push_back(i);
            }
        }
        return out;
    });
}

std::vector<EdgeBend> EdgeBends(const Shape& body) {
    try {
        const Topology all(body);
        std::vector<EdgeBend> out(static_cast<std::size_t>(all.EdgeCount()), EdgeBend::None);
        for (int face = 0; face < all.FaceCount(); ++face) {
            const TopoDS_Face own = all.Face(face);
            for (TopExp_Explorer at(own, TopAbs_EDGE); at.More(); at.Next()) {
                const TopoDS_Edge edge = TopoDS::Edge(at.Current());
                const int index = all.IndexOf(edge);
                const auto& owners = all.FacesAt(index);
                if (owners.size() != 2 || owners.front() != face || BRep_Tool::Degenerated(edge)) {
                    continue;
                }
                const Corner corner = CornerBetween(own, edge, all.Face(owners.back()));
                out[static_cast<std::size_t>(index)] = corner == Corner::Smooth   ? EdgeBend::None
                                                       : corner == Corner::Inward ? EdgeBend::Inward
                                                                                  : EdgeBend::Outward;
            }
        }
        return out;
    } catch (const Standard_Failure&) {
        return {};
    }
}

std::vector<int> TangentFaces(const Shape& body, int face) {
    return Apply([&]() -> std::vector<int> {
        const Topology all(body);
        return all.HasFace(face) ? all.Spread(face, [](int, const Neighbor& next) { return next.corner == Corner::Smooth; })
                                 : std::vector<int>{};
    });
}

std::vector<int> NeighborFaces(const Shape& body, int face) {
    return Apply([&]() -> std::vector<int> {
        const Topology all(body);
        return all.HasFace(face) ? all.Spread(face, [face](int from, const Neighbor&) { return from == face; })
                                 : std::vector<int>{};
    });
}

std::vector<int> PocketFaces(const Shape& body, int face) {
    return Apply([&]() -> std::vector<int> {
        const Topology all(body);
        return all.HasFace(face) ? all.Spread(face, [](int, const Neighbor& next) { return next.corner != Corner::Outward; })
                                 : std::vector<int>{};
    });
}

std::vector<int> RegionFaces(const Shape& body, int face, std::span<const int> boundary) {
    return Apply([&]() -> std::vector<int> {
        const Topology all(body);
        const auto isBoundary = [&](int i) { return std::find(boundary.begin(), boundary.end(), i) != boundary.end(); };
        return all.HasFace(face) ? all.Spread(face, [&](int from, const Neighbor&) { return from == face || !isBoundary(from); })
                                 : std::vector<int>{};
    });
}

std::vector<int> SameSizeFaces(const Shape& body, int face) {
    return Apply([&]() -> std::vector<int> {
        const Topology all(body);
        if (!all.HasFace(face)) {
            return {};
        }
        const auto wanted = SizeOf(all.Face(face));
        std::vector<int> out;
        for (int i = 0; i < all.FaceCount(); ++i) {
            const auto size = SizeOf(all.Face(i));
            if (size.type == wanted.type && size.isHollow == wanted.isHollow && IsClose(size.size, wanted.size)) {
                out.push_back(i);
            }
        }
        return out;
    });
}

std::vector<int> FacesRelatedTo(const Shape& body, std::span<const int> faces, unsigned relations) {
    return Apply([&]() -> std::vector<int> {
        const Topology topology(body);
        std::vector<Place> places;
        for (int i = 0; i < topology.FaceCount(); ++i) {
            places.push_back(PlaceOf(topology.Face(i)));
        }
        std::set<int> found;
        for (const int face : faces) {
            if (!topology.HasFace(face)) {
                continue;
            }
            found.insert(face);
            if ((relations & kSmoothTo) != 0U) {
                for (const int next : TangentFaces(body, face)) {
                    found.insert(next);
                }
            }
            for (int i = 0; i < topology.FaceCount(); ++i) {
                if (AreRelated(places[static_cast<std::size_t>(face)], places[static_cast<std::size_t>(i)], relations)) {
                    found.insert(i);
                }
            }
        }
        return Sorted(found);
    });
}

std::vector<std::pair<int, int>> MirroredFaces(const Shape& body, std::span<const int> faces, const Plane3& plane) {
    return Apply([&]() -> std::vector<std::pair<int, int>> {
        const Topology topology(body);
        const gp_Vec across = ToVector(plane.normal).Normalized();
        const auto mirrored = [&](const gp_Pnt& p) { return p.Translated(across * (-2.0 * gp_Vec(ToPoint(plane.origin), p).Dot(across))); };
        std::vector<Place> places;
        for (int i = 0; i < topology.FaceCount(); ++i) {
            places.push_back(PlaceOf(topology.Face(i)));
        }
        std::vector<std::pair<int, int>> out;
        for (const int face : faces) {
            if (!topology.HasFace(face)) {
                continue;
            }
            const Place& own = places[static_cast<std::size_t>(face)];
            const gp_Pnt middle = mirrored(own.middle);
            for (int i = 0; i < topology.FaceCount(); ++i) {
                const Place& other = places[static_cast<std::size_t>(i)];
                if (i != face && own.size.type == other.size.type && own.size.isHollow == other.size.isHollow &&
                    IsClose(own.size.size, other.size.size) && IsClose(own.area, other.area) && middle.Distance(other.middle) < 1.0e-3) {
                    out.emplace_back(face, i);
                    break;
                }
            }
        }
        return out;
    });
}

double RadiusOfFace(const Shape& body, int face) {
    try {
        const Topology topology(body);
        const auto size = topology.HasFace(face) ? SizeOf(topology.Face(face)) : SizeOfFace();
        return size.isRound ? size.size : -1.0;
    } catch (const Standard_Failure&) {
        return -1.0;
    }
}

bool IsHollowFace(const Shape& body, int face) {
    try {
        const Topology topology(body);
        return topology.HasFace(face) && SizeOf(topology.Face(face)).isHollow;
    } catch (const Standard_Failure&) {
        return false;
    }
}

bool IsSameShape(const Shape& a, const Shape& b) {
    if (!a || !b || IsMesh(a) != IsMesh(b)) {
        return false;
    }
    if (UnwrapShape(a).IsPartner(UnwrapShape(b))) {
        return true; // The same part at two places
    }
    return Apply([&]() -> bool {
        const auto count = [](const Shape& body, TopAbs_ShapeEnum type) { return SubShapes(UnwrapShape(body), type).Extent(); };
        if (count(a, TopAbs_FACE) != count(b, TopAbs_FACE) || count(a, TopAbs_EDGE) != count(b, TopAbs_EDGE)) {
            return false;
        }
        const auto first = MeasureMass(a);
        const auto second = MeasureMass(b);
        if (!first || !second || !IsClose(first.value.volume, second.value.volume) || !IsClose(first.value.area, second.value.area)) {
            return false;
        }
        const auto one = MainInertia(first.value);
        const auto other = MainInertia(second.value);
        return std::equal(one.begin(), one.end(), other.begin(), [](double x, double y) { return IsClose(x, y, 1.0e-4); });
    });
}

bool IsSameVolume(const Shape& a, const Shape& b) {
    const auto first = MeasureMass(a);
    const auto second = MeasureMass(b);
    return first && second && IsClose(first.value.volume, second.value.volume, 1.0e-3);
}

} // namespace spark3d::kernel
