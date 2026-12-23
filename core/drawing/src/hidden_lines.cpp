#include "hidden_lines.hpp"

#include "vec.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepBndLib.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <Bnd_Box.hxx>
#include <HLRAlgo_BiPoint.hxx>
#include <HLRAlgo_EdgeStatus.hxx>
#include <HLRAlgo_Projector.hxx>
#include <HLRBRep_PolyAlgo.hxx>
#include <NCollection_IndexedMap.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS.hxx>
#include <gp_Ax2.hxx>
#include <gp_Dir.hxx>
#include <gp_Pnt.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <optional>
#include <tuple>
#include <utility>

namespace spark3d::drawing::detail {

namespace {

constexpr double kSame = 1.0e-5;

using Segment = std::pair<Vec2, Vec2>;
using Place = std::pair<long long, long long>;

gp_Dir Direction(const Vec3& d) { return {d.x, d.y, d.z}; }

Place Rounded(const Vec2& p) {
    return {std::llround(p.u * 1.0e6), std::llround(p.v * 1.0e6)};
}

/// Joins pieces that meet at their ends.
std::vector<std::vector<Vec2>> Chains(const std::vector<Segment>& pieces) {
    std::multimap<Place, std::size_t> ends;
    for (std::size_t i = 0; i < pieces.size(); ++i) {
        ends.emplace(Rounded(pieces[i].first), i);
        ends.emplace(Rounded(pieces[i].second), i);
    }
    std::vector<bool> used(pieces.size(), false);
    const auto follow = [&](std::vector<Vec2>& chain) {
        for (bool found = true; found;) {
            found = false;
            const Place here = Rounded(chain.back());
            const auto [from, to] = ends.equal_range(here);
            if (std::distance(from, to) > 2) {
                return; // Lines cross here, so nothing says which one goes on.
            }
            for (auto it = from; it != to; ++it) {
                if (!used[it->second]) {
                    used[it->second] = true;
                    const auto& piece = pieces[it->second];
                    chain.push_back(Rounded(piece.first) == here ? piece.second : piece.first);
                    found = true;
                    break;
                }
            }
        }
    };
    std::vector<std::vector<Vec2>> out;
    for (std::size_t i = 0; i < pieces.size(); ++i) {
        if (used[i]) {
            continue;
        }
        used[i] = true;
        std::vector<Vec2> chain{pieces[i].first, pieces[i].second};
        follow(chain);
        std::reverse(chain.begin(), chain.end());
        follow(chain);
        out.push_back(std::move(chain));
    }
    return out;
}

/// The tip of a cone in the view, if the face reaches it.
std::optional<Vec2> TipOf(const TopoDS_Shape& owner, const Frame& frame) {
    if (owner.ShapeType() != TopAbs_FACE) {
        return std::nullopt;
    }
    const BRepAdaptor_Surface surface(TopoDS::Face(owner));
    if (surface.GetType() != GeomAbs_Cone) {
        return std::nullopt;
    }
    const gp_Pnt tip = surface.Cone().Apex();
    for (const double v : {surface.FirstVParameter(), surface.LastVParameter()}) {
        if (surface.Value(surface.FirstUParameter(), v).Distance(tip) < 1.0e-4) {
            return Project(frame, {tip.X(), tip.Y(), tip.Z()});
        }
    }
    return std::nullopt;
}

/// The curve that a chain of points stands for. `owner` is the edge or the face that it belongs to.
Curve Fitted(std::vector<Vec2> chain, const TopoDS_Shape& owner, const Frame& frame, double slack) {
    const Vec2 from = chain.front();
    const Vec2 to = chain.back();
    double reach = kSame;
    if (owner.ShapeType() == TopAbs_FACE) {
        const auto type = BRepAdaptor_Surface(TopoDS::Face(owner)).GetType();
        if (type == GeomAbs_Cylinder || type == GeomAbs_Cone) {
            reach = slack; // Their outlines are straight, but those of their meshes only nearly.
        }
    }
    if (std::all_of(chain.begin(), chain.end(), [&](const Vec2& p) { return Distance(p, Closest(p, from, to)) < reach; }) &&
        Distance(from, to) > kSame) {
        if (const auto tip = TipOf(owner, frame)) {
            // The outline of a mesh stops at the last triangles before the tip.
            const Vec2 along = Unit(Sub(to, from));
            const double length = Distance(from, to);
            const double place = Dot(Sub(*tip, from), along);
            if (std::abs(Cross(along, Sub(*tip, from))) < 0.01 * length && std::abs(place - 0.5 * length) < length) {
                return place < 0.5 * length ? Line(*tip, to) : Line(from, *tip);
            }
        }
        return Line(from, to);
    }
    if (owner.ShapeType() == TopAbs_EDGE) {
        const BRepAdaptor_Curve curve(TopoDS::Edge(owner));
        if (curve.GetType() == GeomAbs_Circle) {
            const gp_Circ circle = curve.Circle();
            const gp_Dir axis = circle.Axis().Direction();
            if (std::abs(Dot(Vec3{axis.X(), axis.Y(), axis.Z()}, TowardViewer(frame))) > 1.0 - 1.0e-9) {
                const gp_Pnt middle = circle.Location();
                const Vec2 center = Project(frame, {middle.X(), middle.Y(), middle.Z()});
                double sweep = 0.0;
                for (std::size_t i = 0; i + 1 < chain.size(); ++i) {
                    const Vec2 a = Sub(chain[i], center);
                    const Vec2 b = Sub(chain[i + 1], center);
                    sweep += std::atan2(Cross(a, b), Dot(a, b));
                }
                const Vec2 start = Sub(sweep > 0.0 ? from : to, center);
                return Arc(center, circle.Radius(), std::atan2(start.v, start.u), std::min(std::abs(sweep), 2.0 * kPi));
            }
        }
    }
    Curve out;
    out.kind = Curve::Kind::Polyline;
    out.points = std::move(chain);
    return out;
}

/// The coils of a thread lie right behind the rim of its shaft. Their meshes differ a little, so
/// thousands of slivers of them would show beside the rim.
void DropBehindCircles(MeshLines& lines) {
    std::vector<Curve> circles;
    for (const auto& drawn : lines.curves) {
        if (drawn.line == LineClass::Visible && drawn.curve.kind == Curve::Kind::Arc && drawn.curve.sweep > 2.0 * kPi - 1.0e-6) {
            circles.push_back(drawn.curve);
        }
    }
    const double reach = 2.0 * lines.slack;
    std::erase_if(lines.curves, [&](const DrawnCurve& drawn) {
        return drawn.curve.kind != Curve::Kind::Arc && std::any_of(circles.begin(), circles.end(), [&](const Curve& circle) {
                   return std::all_of(drawn.curve.points.begin(), drawn.curve.points.end(),
                                      [&](const Vec2& p) { return std::abs(Distance(p, circle.center) - circle.radius) < reach; });
               });
    });
}

} // namespace

bool NeedsMesh(const TopoDS_Shape& shape) {
    NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher> faces;
    TopExp::MapShapes(shape, TopAbs_FACE, faces);
    for (int i = 1; i <= faces.Extent(); ++i) {
        const auto type = BRepAdaptor_Surface(TopoDS::Face(faces.FindKey(i)), false).GetType();
        if (type != GeomAbs_Plane && type != GeomAbs_Cylinder && type != GeomAbs_Cone && type != GeomAbs_Sphere && type != GeomAbs_Torus) {
            return true;
        }
    }
    return false;
}

MeshLines LinesFromMesh(const TopoDS_Shape& shape, const Frame& frame) {
    MeshLines out;
    Bnd_Box bounds;
    BRepBndLib::Add(shape, bounds);
    if (bounds.IsVoid()) {
        return out;
    }
    constexpr double kAngle = 0.15; // Between two pieces of a curve
    out.slack = std::max(3.0e-4 * std::sqrt(bounds.SquareExtent()), 1.0e-3);
    const BRepMesh_IncrementalMesh mesh(shape, out.slack, false, kAngle, true);

    const opencascade::handle<HLRBRep_PolyAlgo> algorithm = new HLRBRep_PolyAlgo();
    algorithm->Load(shape);
    algorithm->Projector(HLRAlgo_Projector(gp_Ax2(gp_Pnt(0, 0, 0), Direction(TowardViewer(frame)), Direction(frame.right))));
    algorithm->Update();

    // The pieces of one edge or outline, by what they look like.
    NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher> owners;
    std::map<std::tuple<LineClass, bool, int>, std::vector<Segment>> pieces;
    for (algorithm->InitHide(); algorithm->MoreHide(); algorithm->NextHide()) {
        HLRAlgo_EdgeStatus status;
        TopoDS_Shape owner;
        bool isSmooth = false;
        bool isSeam = false;
        bool isOutline = false;
        bool isInner = false;
        const auto& points = algorithm->Hide(status, owner, isSmooth, isSeam, isOutline, isInner);
        const Vec2 from{points.PntP1.X(), points.PntP1.Y()};
        const Vec2 way = Sub({points.PntP2.X(), points.PntP2.Y()}, from);
        if (Length(way) <= 1.0e-9 || (isSeam && !isOutline)) {
            continue;
        }
        const int index = owners.Add(owner);
        const auto add = [&](double start, double end, LineClass line) {
            if (end - start > 1.0e-9) {
                pieces[{line, isOutline, index}].emplace_back(Add(from, Mul(way, start)), Add(from, Mul(way, end)));
            }
        };
        const bool isTangent = isSmooth && !isOutline;
        double done = 0.0;
        for (int i = 1; i <= status.NbVisiblePart(); ++i) {
            double start = 0.0;
            double end = 0.0;
            float startSlack = 0.0F;
            float endSlack = 0.0F;
            status.VisiblePart(i, start, startSlack, end, endSlack);
            add(start, end, isTangent ? LineClass::Tangent : LineClass::Visible);
            if (!isTangent) {
                add(done, start, LineClass::Hidden);
            }
            done = std::max(done, end);
        }
        if (!isTangent) {
            add(done, 1.0, LineClass::Hidden);
        }
    }
    for (const auto line : {LineClass::Visible, LineClass::Tangent, LineClass::Hidden}) {
        for (const auto& [key, found] : pieces) {
            if (std::get<0>(key) != line) {
                continue;
            }
            for (auto& chain : Chains(found)) {
                out.curves.push_back({Fitted(std::move(chain), owners.FindKey(std::get<2>(key)), frame, out.slack), line});
            }
        }
    }
    DropBehindCircles(out);
    return out;
}

} // namespace spark3d::drawing::detail
