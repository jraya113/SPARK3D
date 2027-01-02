#include "threaded_walls.hpp"

#include "spark3d/kernel/helical_faces.hpp"
#include "spark3d/kernel/helical_features.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/occt_shape.hpp"

#include <BOPTools_AlgoTools3D.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BOPAlgo_GlueEnum.hxx>
#include <BRepAlgoAPI_Common.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepGProp_Face.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepTools.hxx>
#include <Bnd_Box.hxx>
#include <IntTools_Context.hxx>
#include <Standard_Failure.hxx>
#include <TopExp.hxx>
#include <TopoDS.hxx>
#include <gp_Cylinder.hxx>
#include <gp_Trsf.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <utility>
#include <vector>

namespace spark3d::kernel::detail {

namespace {

constexpr double kNear = 1.0e-4;

struct Range {
    double low = 1.0e9;
    double high = -1.0e9;
    void Add(const Range& other) {
        low = std::min(low, other.low);
        high = std::max(high, other.high);
    }
};

/// A groove that winds around the round face `wall`.
struct Groove {
    Frame frame;
    std::array<Flank, 2> sides; // The lower one first
    double wall = 0.0;          // Radii
    double root = 0.0;
    Range wallHeights;
    Range heights;              // Of the groove
    std::optional<double> start; // Angles of flat ends, along the rise
    std::optional<double> end;
};

Range HeightsOf(const TopoDS_Shape& shape, const Frame& frame) {
    gp_Trsf turn;
    turn.SetTransformation(gp_Ax3(frame.axes));
    Bnd_Box box;
    BRepBndLib::AddOptimal(BRepBuilderAPI_Transform(shape, turn, true).Shape(), box, false, false);
    return box.IsVoid() ? Range{} : Range{box.CornerMin().Z(), box.CornerMax().Z()};
}

struct Spot {
    gp_Pnt at;
    gp_Dir normal; // Out of the body
};

std::optional<Spot> SpotOn(const TopoDS_Face& face) {
    gp_Pnt at;
    gp_Pnt2d uv;
    if (BOPTools_AlgoTools3D::PointInFace(face, at, uv, new IntTools_Context()) != 0) {
        return std::nullopt;
    }
    gp_Vec normal;
    BRepGProp_Face(face).Normal(uv.X(), uv.Y(), at, normal);
    return normal.Magnitude() > gp::Resolution() ? std::optional(Spot{at, gp_Dir(normal)}) : std::nullopt;
}

/// The round faces around the axis with one of two radii, on which the groove would go into the material.
void FindWall(const ShapeMap& faces, double near, double far, Groove& groove) {
    for (int i = 1; i <= faces.Extent(); ++i) {
        const BRepAdaptor_Surface surface(TopoDS::Face(faces(i)));
        if (surface.GetType() != GeomAbs_Cylinder || !surface.Cylinder().Axis().Direction().IsParallel(groove.frame.axes.Direction(), 1.0e-6) ||
            groove.frame.Radius(surface.Cylinder().Location()) > kNear) {
            continue;
        }
        const auto spot = SpotOn(TopoDS::Face(faces(i)));
        if (!spot) {
            continue;
        }
        const bool isHole = spot->normal.Dot(gp_Dir(groove.frame.Outwards(groove.frame.Angle(spot->at)))) < 0.0;
        const double radius = surface.Cylinder().Radius();
        if (std::abs(radius - (isHole ? near : far)) < 2.0 * kHelixOff) {
            groove.wall = radius;
            groove.root = isHole ? far : near;
            groove.wallHeights.Add(HeightsOf(faces(i), groove.frame));
        }
    }
}

/// Flat ends of the groove that stand along the axis.
void FindEnds(const ShapeMap& faces, double from, double to, Groove& groove) {
    const double up = groove.sides[0].rise > 0.0 ? 1.0 : -1.0;
    const auto [least, most] = std::minmax(groove.wall, groove.root);
    for (int i = 1; i <= faces.Extent(); ++i) {
        const BRepAdaptor_Surface surface(TopoDS::Face(faces(i)));
        const auto spot = surface.GetType() == GeomAbs_Plane ? SpotOn(TopoDS::Face(faces(i))) : std::nullopt;
        if (!spot || !spot->normal.IsNormal(groove.frame.axes.Direction(), 1.0e-6) ||
            std::abs(gp_Vec(groove.frame.axes.Location(), spot->at).Dot(gp_Vec(spot->normal))) > 1.0e-3 ||
            groove.frame.Radius(spot->at) < least - kHelixOff || groove.frame.Radius(spot->at) > most + kHelixOff) {
            continue;
        }
        const double angle = groove.frame.Angle(spot->at);
        const double height = groove.frame.Height(spot->at);
        for (const bool isStart : {true, false}) {
            const double about = isStart ? from : to;
            const double here = about + std::remainder(up * angle - about, kTurn);
            const double middle = 0.5 * (groove.sides[0].At(groove.wall) + groove.sides[1].At(groove.wall)) + groove.sides[0].rise * up * here;
            if (std::abs(here - about) < 0.5 && std::abs(height - middle) < 0.6 * std::abs(groove.sides[0].rise) * kTurn) {
                (isStart ? groove.start : groove.end) = here;
            }
        }
    }
}

std::optional<Groove> GrooveAround(const ShapeMap& faces, const gp_Ax1& axis) {
    Groove out{Frame(axis), {}, 0.0, 0.0, {}, {}, {}, {}};
    std::vector<Flank> found;
    for (int i = 1; i <= faces.Extent(); ++i) {
        const TopoDS_Face& face = TopoDS::Face(faces(i));
        if (BRepAdaptor_Surface(face, false).GetType() < GeomAbs_BezierSurface) {
            continue;
        }
        const auto spot = SpotOn(face);
        if (const auto flank = spot ? FlankOf(face, i - 1, spot->normal, out.frame) : std::nullopt) {
            found.push_back(*flank);
            out.heights.Add(HeightsOf(face, out.frame));
        }
    }
    found = JoinFlanks(found);
    if (found.size() != 2 || found[0].looksUp == found[1].looksUp || std::abs(found[0].rise - found[1].rise) > 1.0e-3) {
        return std::nullopt;
    }
    // Seen from inside a groove, its lower side looks up.
    out.sides = found[0].looksUp ? std::array{found[0], found[1]} : std::array{found[1], found[0]};
    FindWall(faces, std::min(found[0].near, found[1].near), std::max(found[0].far, found[1].far), out);
    if (out.wall <= 0.0) {
        return std::nullopt;
    }
    const double rise = out.sides[0].rise;
    const double up = rise > 0.0 ? 1.0 : -1.0;
    out.sides[1].Shift(up * std::floor((out.sides[1].At(out.wall) - out.sides[0].At(out.wall)) / (std::abs(rise) * kTurn)));
    Range angles;
    for (const Flank& side : out.sides) {
        angles.Add({std::min(up * side.first, up * side.last), std::max(up * side.first, up * side.last)});
    }
    FindEnds(faces, angles.low, angles.high, out);
    // Otherwise it runs out through a face across the axis, or out of the body.
    out.start = out.start ? *out.start : angles.low;
    out.end = out.end ? *out.end : angles.high;
    return out;
}

std::optional<Groove> GrooveIn(const TopoDS_Shape& body) {
    ShapeMap faces;
    TopExp::MapShapes(body, TopAbs_FACE, faces);
    std::vector<gp_Ax1> axes;
    for (int i = 1; i <= faces.Extent(); ++i) {
        const BRepAdaptor_Surface surface(TopoDS::Face(faces(i)), false);
        if (surface.GetType() == GeomAbs_Cylinder && std::none_of(axes.begin(), axes.end(), [&](const gp_Ax1& a) {
                return a.Direction().IsParallel(surface.Cylinder().Axis().Direction(), 1.0e-6) && gp_Lin(a).Distance(surface.Cylinder().Location()) < kNear;
            })) {
            axes.push_back(surface.Cylinder().Axis());
        }
    }
    for (const auto& axis : axes) {
        if (auto groove = GrooveAround(faces, axis)) {
            return groove;
        }
    }
    return std::nullopt;
}

TopoDS_Shape Disc(const Frame& frame, double radius, const Range& heights) {
    return BRepPrimAPI_MakeCylinder(gp_Ax2(frame.At(0.0, 0.0, heights.low), frame.axes.Direction()), radius, heights.high - heights.low).Shape();
}

TopoDS_Shape Ring(const Frame& frame, double one, double other, const Range& heights) {
    return RunBoolean<BRepAlgoAPI_Cut>(Disc(frame, std::max(one, other), heights), Disc(frame, std::min(one, other), heights));
}

/// The body with its whole round face instead of the groove.
TopoDS_Shape WithoutGroove(const TopoDS_Shape& body, const Groove& groove) {
    // First a little too much, because the strips that are left of the wall would not become one face.
    const double more = 0.25 * (groove.root - groove.wall);
    const TopoDS_Shape filled = RunBoolean<BRepAlgoAPI_Fuse>(body, Ring(groove.frame, groove.root + more, groove.wall - more, groove.wallHeights));
    if (filled.IsNull()) {
        return {};
    }
    const TopoDS_Shape plain = RunBoolean<BRepAlgoAPI_Cut>(filled, Ring(groove.frame, groove.wall, groove.wall - 2.0 * more, groove.wallHeights));
    if (plain.IsNull()) {
        return {};
    }
    TopologyTracker nobody(plain, nullptr);
    return UnifyFaces(plain, nobody);
}

/// The faces of `plain` at the places of the open ones. Nothing when one of those is not there any more.
std::optional<ShapeMap> SameFaces(const TopoDS_Shape& plain, const ShapeMap& open) {
    ShapeMap faces;
    TopExp::MapShapes(plain, TopAbs_FACE, faces);
    ShapeMap out;
    for (int i = 1; i <= open.Extent(); ++i) {
        const auto spot = SpotOn(TopoDS::Face(open(i)));
        bool isThere = false;
        for (int k = 1; k <= faces.Extent() && spot && !isThere; ++k) {
            const BRepExtrema_DistShapeShape between(BRepBuilderAPI_MakeVertex(spot->at).Vertex(), faces(k));
            isThere = between.IsDone() && between.Value() < 1.0e-5;
            if (isThere) {
                out.Add(faces(k));
            }
        }
        if (!isThere) {
            return std::nullopt;
        }
    }
    return out;
}

/// Everything that is nearer than `thickness` to the groove, in pieces of less than a turn. Where the walls of two turns
/// meet, one piece would run into itself.
std::vector<TopoDS_Shape> WiderGroove(const Groove& groove, double thickness) {
    const double into = groove.root > groove.wall ? 1.0 : -1.0;
    const double rise = groove.sides[0].rise;
    const double up = rise > 0.0 ? 1.0 : -1.0;
    const double middle = 0.5 * (groove.wall + groove.root);
    const auto wider = [&](const Flank& side) { return thickness * std::hypot(1.0, side.slope, rise / middle); };
    const double inner = groove.wall + 0.3 * into * thickness;
    const double outer = groove.root + into * thickness;
    const double from = *groove.start - thickness / middle;
    const double to = *groove.end + thickness / middle;
    const int pieces = static_cast<int>(std::ceil((to - from) / (0.7 * kTurn)));
    const double step = (to - from) / pieces;
    const double most = std::max(wider(groove.sides[0]), wider(groove.sides[1]));
    const TopoDS_Shape within = Disc(groove.frame, 2.0 * std::max(outer, inner), {groove.heights.low - most, groove.heights.high + most});

    std::vector<TopoDS_Shape> out;
    for (int i = 0; i < pieces; ++i) {
        const double angle = up * (from + i * step);
        const auto at = [&](double radius, int side) {
            const Flank& flank = groove.sides[static_cast<std::size_t>(side)];
            return groove.frame.At(radius, angle, flank.At(radius) + rise * angle + (side == 0 ? -1.0 : 1.0) * wider(flank));
        };
        BRepBuilderAPI_MakePolygon border(at(inner, 0), at(outer, 0), at(outer, 1), at(inner, 1), true);
        HelixSpec helix;
        const gp_Pnt foot = groove.frame.axes.Location();
        const gp_Dir& along = groove.frame.axes.Direction();
        helix.axis = {{foot.X(), foot.Y(), foot.Z()}, {along.X(), along.Y(), along.Z()}};
        helix.pitch = std::abs(rise) * kTurn;
        helix.turns = step / kTurn;
        helix.leftHanded = rise < 0.0;
        const auto swept = SweepHelix(WrapShape(BRepBuilderAPI_MakeFace(border.Wire(), true).Face()), helix);
        if (!swept) {
            return {};
        }
        const Range heights = HeightsOf(UnwrapShape(swept.value), groove.frame);
        const bool isInside = heights.low >= groove.heights.low - most && heights.high <= groove.heights.high + most;
        out.push_back(isInside ? UnwrapShape(swept.value) : RunBoolean<BRepAlgoAPI_Common>(UnwrapShape(swept.value), within));
    }
    return out;
}

/// The body without the room inside. It touches the surface at the open faces and nowhere else, and told so, the library
/// does not look for cuts between the sides of the thread and those of the room. That would take most of the time.
TopoDS_Shape Emptied(const TopoDS_Shape& body, const TopoDS_Shape& room, TopologyTracker& tracker) {
    ShapeList objects;
    objects.Append(WorkingCopy(body, &tracker, ShareCurves(body, room)));
    ShapeList tools;
    tools.Append(WorkingCopy(room));
    BRepAlgoAPI_Cut cut;
    cut.SetArguments(objects);
    cut.SetTools(tools);
    cut.SetGlue(BOPAlgo_GlueShift);
    cut.Build();
    if (!cut.IsDone() || cut.Shape().IsNull()) {
        return {};
    }
    objects.Append(tools.First());
    tracker.Apply(objects, cut);
    return cut.Shape();
}

} // namespace

TopoDS_Shape ThreadedWalls(
    const TopoDS_Shape& body, const ShapeMap& open, double thickness, const PlainWalls& hollow, TopologyTracker& tracker, TimeLimit& limit) {
    try {
        const auto groove = GrooveIn(body);
        const TopoDS_Shape plain = groove ? WithoutGroove(body, *groove) : TopoDS_Shape();
        if (plain.IsNull()) {
            return {};
        }
        const auto openings = SameFaces(plain, open);
        const TopoDS_Shape walls = openings ? hollow(plain, *openings) : TopoDS_Shape();
        if (walls.IsNull()) {
            return {};
        }
        TopoDS_Shape room = RunBoolean<BRepAlgoAPI_Cut>(plain, walls);
        for (const TopoDS_Shape& piece : WiderGroove(*groove, thickness)) {
            if (room.IsNull() || piece.IsNull() || limit.IsOver()) {
                return {};
            }
            room = RunBoolean<BRepAlgoAPI_Cut>(room, piece);
        }
        return room.IsNull() ? room : Emptied(body, room, tracker);
    } catch (const Standard_Failure&) {
        return {};
    }
}

} // namespace spark3d::kernel::detail
