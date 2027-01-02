#include "weld_borders.hpp"

#include "kernel_helpers.hpp"
#include "solid_helpers.hpp"
#include "weld_sweep.hpp"

#include <BRepAdaptor_Surface.hxx>
#include <BRepAlgoAPI_Common.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <GeomAdaptor_Curve.hxx>
#include <TopoDS.hxx>
#include <gp_Cylinder.hxx>
#include <gp_Pln.hxx>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <numbers>
#include <optional>
#include <utility>

namespace spark3d::kernel::weld {

namespace {

constexpr double kBeside = 1.0e-3; // Points that are further from a face are beside it, in mm

/// Whether one face goes on where the other one ends, without an edge that a weld could hang over.
bool IsSameSurface(const TopoDS_Face& a, const TopoDS_Face& b) {
    const BRepAdaptor_Surface one(a);
    const BRepAdaptor_Surface two(b);
    if (one.GetType() != two.GetType() || a.Orientation() != b.Orientation()) {
        return false;
    }
    if (one.GetType() == GeomAbs_Plane) {
        return one.Plane().Axis().IsParallel(two.Plane().Axis(), 1.0e-4) && one.Plane().Distance(two.Plane().Location()) < kTouch;
    }
    return one.GetType() == GeomAbs_Cylinder && one.Cylinder().Axis().IsCoaxial(two.Cylinder().Axis(), 1.0e-4, kTouch) &&
           std::abs(one.Cylinder().Radius() - two.Cylinder().Radius()) < kTouch;
}

void AddOnce(const TopoDS_Face& face, std::vector<TopoDS_Face>& to) {
    if (std::none_of(to.begin(), to.end(), [&](const TopoDS_Face& own) { return own.IsSame(face); })) {
        to.push_back(face);
    }
}

/// The face with those of its part that lie in the same surface.
void AddWithNeighbors(const TopoDS_Face& face, const std::vector<TopoDS_Shape>& parts, std::vector<TopoDS_Face>& to) {
    AddOnce(face, to);
    for (const auto& part : parts) {
        const ShapeMap all = SubShapes(part, TopAbs_FACE);
        if (!all.Contains(face)) {
            continue;
        }
        for (int i = 1; i <= all.Extent(); ++i) {
            if (const TopoDS_Face& other = TopoDS::Face(all.FindKey(i)); IsSameSurface(face, other)) {
                AddOnce(other, to);
            }
        }
    }
}

/// From `size` below to `size` above, along `way`.
TopoDS_Shape Thick(const TopoDS_Shape& flat, const gp_Vec& way, double size) {
    gp_Trsf down;
    down.SetTranslation(way * -size);
    return BRepPrimAPI_MakePrism(CopyOf(flat).Moved(TopLoc_Location(down)), way * (2.0 * size)).Shape();
}

/// What of the solid is inside the other shape. The solid itself when all of it is, so that its faces stay as they are.
TopoDS_Shape Inside(const TopoDS_Shape& solid, const TopoDS_Shape& other) {
    constexpr double kLeast = 1.0e-5; // Of the volume
    BRepAlgoAPI_Common common(CopyOf(solid), other);
    if (!common.IsDone()) {
        return solid;
    }
    const TopoDS_Shape rest = OutsideOf(common.Shape(), {}, false); // The largest piece
    const double whole = detail::VolumeOf(solid);
    const double left = rest.IsNull() ? 0.0 : detail::VolumeOf(rest);
    return left <= kLeast * whole || left >= (1.0 - kLeast) * whole ? solid : rest;
}

/// What the seam goes over on a way, such as a gap.
TopoDS_Shape Strip(const Seam& seam, const gp_Vec& way) {
    return BRepPrimAPI_MakePrism(BRepBuilderAPI_MakeEdge(seam.curve, std::min(seam.from, seam.to), std::max(seam.from, seam.to)).Edge(), way).Shape();
}

/// The place across the gap from the end of a seam: the corner of the other part when there is one.
gp_Pnt Across(const gp_Pnt& from, const std::vector<TopoDS_Face>& faces, double gap) {
    gp_Pnt nearest = from;
    double least = 1.0e9;
    gp_Pnt corner = from;
    double toCorner = 2.0 * gap; // Further ones belong to a part that is longer or shorter.
    for (const auto& face : faces) {
        const BRepExtrema_DistShapeShape distance(BRepBuilderAPI_MakeVertex(from).Vertex(), face);
        if (distance.IsDone() && distance.Value() < least) {
            least = distance.Value();
            nearest = distance.PointOnShape2(1);
        }
        const ShapeMap vertices = SubShapes(face, TopAbs_VERTEX);
        for (int i = 1; i <= vertices.Extent(); ++i) {
            const gp_Pnt at = BRep_Tool::Pnt(TopoDS::Vertex(vertices.FindKey(i)));
            if (at.Distance(from) < toCorner) {
                toCorner = at.Distance(from);
                corner = at;
            }
        }
    }
    return toCorner < 2.0 * gap ? corner : nearest;
}

/// The gap between two plates, from corner to corner.
TopoDS_Shape BetweenEdges(const Seam& seam, const std::vector<TopoDS_Face>& faces, const gp_Vec& normal) {
    const gp_Pnt start = seam.curve->Value(seam.from);
    const gp_Pnt end = seam.curve->Value(seam.to);
    BRepBuilderAPI_MakePolygon outline;
    for (const gp_Pnt& at : {start, end, Across(end, faces, seam.gap), Across(start, faces, seam.gap)}) {
        outline.Add(at.Translated(normal * gp_Vec(at, start).Dot(normal)));
    }
    outline.Close();
    return BRepBuilderAPI_MakeFace(outline.Wire(), true).Face();
}

} // namespace

Ground::Ground(const Chain& chain, const std::vector<TopoDS_Shape>& parts) : chain_(chain) {
    for (std::size_t i = 0; i < 2; ++i) {
        auto& side = sides_[i];
        for (const auto& seam : chain.seams) {
            AddWithNeighbors(i == 0 ? seam.first : seam.second, parts, side.faces);
        }
        side.isFlat = BRepAdaptor_Surface(side.faces.front()).GetType() == GeomAbs_Plane &&
                      std::all_of(side.faces.begin(), side.faces.end(), [&](const TopoDS_Face& face) { return IsSameSurface(side.faces.front(), face); });
    }
}

double Ground::WidthAt(std::size_t side, const gp_Pnt& from, const gp_Vec& way, double wanted) const {
    const auto isOver = [&](double width) {
        const gp_Pnt at = from.Translated(way * width);
        const auto& faces = sides_[side].faces;
        return std::any_of(faces.begin(), faces.end(), [&](const TopoDS_Face& face) { return DistanceTo(face, OnSurface(face, at)) < kBeside; });
    };
    if (isOver(wanted)) {
        return wanted;
    }
    double low = 0.0;
    double high = wanted;
    while (high - low > 0.1 * kBeside) {
        const double middle = 0.5 * (low + high);
        (isOver(middle) ? low : high) = middle;
    }
    return low;
}

std::vector<TopoDS_Shape> Ground::ThickNear(std::size_t side, const TopoDS_Shape& solid, const gp_Vec& way, double size) const {
    Bnd_Box around;
    BRepBndLib::Add(solid, around);
    around.Enlarge(size);
    std::vector<TopoDS_Shape> out;
    for (const auto& face : sides_[side].faces) {
        Bnd_Box own;
        BRepBndLib::Add(face, own);
        if (!around.IsOut(own)) {
            out.push_back(Thick(face, way, size));
        }
    }
    return out;
}

TopoDS_Shape Ground::Over(std::size_t side, const TopoDS_Shape& solid, double size) const {
    if (!sides_[side].isFlat) {
        return {};
    }
    // Along the other face, so that nothing of a weld between faces that lean is behind its root.
    std::optional<gp_Vec> way;
    bool isEven = true;
    bool isUpright = true;
    std::vector<TopoDS_Shape> strips;
    for (const auto& seam : chain_.seams) {
        for (const double share : {0.1, 0.5, 0.9}) {
            const auto station = StationAt(seam, std::lerp(seam.from, seam.to, share));
            if (!station) {
                return {};
            }
            const gp_Vec& own = side == 0 ? station->second : station->first;
            if (!way) {
                way = own;
            }
            isEven = isEven && way->Angle(own) < 1.0e-3;
            isUpright = isUpright && station->Angle() < 0.5 * std::numbers::pi + 0.02;
            if (side == 0 && seam.gap > kTouch && share == 0.5) {
                strips.push_back(Strip(seam, station->first * (seam.gap + 0.01)));
            }
        }
    }
    if (!isEven) {
        const auto normal = isUpright ? NormalAt(sides_[side].faces.front(), chain_.seams.front().curve->Value(chain_.seams.front().from)) : std::nullopt;
        if (!normal) {
            return {};
        }
        way = normal;
    }
    auto over = ThickNear(side, solid, *way, size);
    std::transform(strips.begin(), strips.end(), std::back_inserter(over), [&](const TopoDS_Shape& strip) { return Thick(strip, *way, size); });
    return over.empty() ? TopoDS_Shape() : Joined(over);
}

TopoDS_Shape Ground::Trimmed(const TopoDS_Shape& solid, double size) const {
    TopoDS_Shape out = solid;
    for (const std::size_t side : {std::size_t{0}, std::size_t{1}}) {
        if (const TopoDS_Shape over = Over(side, out, size); !over.IsNull()) {
            out = Inside(out, over);
        }
    }
    return out;
}

TopoDS_Shape Ground::TrimmedOverBoth(const TopoDS_Shape& solid, double size) const {
    if (!sides_[0].isFlat || !sides_[1].isFlat || chain_.isClosed) {
        return solid;
    }
    const auto normal = NormalAt(sides_[0].faces.front(), chain_.seams.front().curve->Value(chain_.seams.front().from));
    if (!normal) {
        return solid;
    }
    auto over = ThickNear(0, solid, *normal, size);
    auto more = ThickNear(1, solid, *normal, size);
    std::move(more.begin(), more.end(), std::back_inserter(over));
    for (const auto& seam : chain_.seams) {
        if (seam.gap <= kTouch) {
            continue;
        }
        if (GeomAdaptor_Curve(seam.curve).GetType() != GeomAbs_Line) {
            return solid;
        }
        over.push_back(Thick(BetweenEdges(seam, sides_[1].faces, *normal), *normal, size));
    }
    return Inside(solid, Joined(over));
}

} // namespace spark3d::kernel::weld
