#include "spark3d/kernel/helical_features.hpp"

#include "occt_helpers.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/kernel/solid_features.hpp"

#include <BRepAdaptor_Surface.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <BRepLib.hxx>
#include <BRepOffsetAPI_MakePipeShell.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepTools.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <Geom2d_BezierCurve.hxx>
#include <Geom2d_Line.hxx>
#include <Geom2d_TrimmedCurve.hxx>
#include <GeomAPI_PointsToBSpline.hxx>
#include <GeomAPI_ProjectPointOnSurf.hxx>
#include <GeomLProp_SLProps.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Geom_ConicalSurface.hxx>
#include <Geom_CylindricalSurface.hxx>
#include <NCollection_Array1.hxx>
#include <NCollection_IndexedDataMap.hxx>
#include <NCollection_List.hxx>
#include <TopExp.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Solid.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Ax3.hxx>
#include <gp_Cylinder.hxx>
#include <gp_Lin.hxx>
#include <gp_Pln.hxx>
#include <gp_Trsf.hxx>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>
#include <vector>

namespace spark3d::kernel {

namespace {

using Out = Result<Shape>;
constexpr double kTurn = 2.0 * std::numbers::pi;

/// A helix that starts on the X axis of `frame`, at `radius` from its Z axis.
/// With `isDivided`, every turn is an edge of its own.
TopoDS_Wire MakeHelix(const gp_Ax3& frame, double radius, const HelixSpec& helix, bool isDivided = false) {
    const double slope = helix.taperDegrees * std::numbers::pi / 180.0;
    const double around = kTurn * helix.turns * (helix.leftHanded ? -1.0 : 1.0);
    const double along = std::abs(helix.pitch) * helix.turns / std::cos(slope);
    Handle(Geom_Surface) surface;
    if (std::abs(slope) < 1.0e-9) {
        surface = new Geom_CylindricalSurface(frame, radius);
    } else {
        surface = new Geom_ConicalSurface(frame, slope, radius);
    }
    const double fadeIn = kTurn * helix.start.fadeDegrees / 360.0;
    const double flatIn = kTurn * helix.start.flatDegrees / 360.0;
    const double fadeOut = kTurn * helix.end.fadeDegrees / 360.0;
    const double flatOut = kTurn * helix.end.flatDegrees / 360.0;
    if (fadeIn + flatIn + fadeOut + flatOut > 0.0) {
        // Along the surface: how far around, and how far up
        const double turn = helix.leftHanded ? -1.0 : 1.0;
        const double rise = along / std::abs(around);
        BRepBuilderAPI_MakeWire wire;
        gp_Pnt2d at(0.0, 0.0);
        const auto add = [&](const Handle(Geom2d_Curve)& curve) {
            const TopoDS_Edge piece = BRepBuilderAPI_MakeEdge(curve, surface).Edge();
            BRepLib::BuildCurves3d(piece);
            wire.Add(piece);
        };
        const auto straight = [&](double angle, double slopeOfPiece) {
            if (angle > 0.0) {
                const gp_Pnt2d to(at.X() + turn * angle, at.Y() + slopeOfPiece * angle);
                add(new Geom2d_TrimmedCurve(new Geom2d_Line(at, gp_Dir2d(gp_Vec2d(at, to))), 0.0, at.Distance(to)));
                at = to;
            }
        };
        const auto fade = [&](double angle, bool in) {
            if (angle > 0.0) {
                NCollection_Array1<gp_Pnt2d> poles(1, 3);
                poles(1) = at;
                poles(3) = gp_Pnt2d(at.X() + turn * angle, at.Y() + 0.5 * rise * angle);
                poles(2) = gp_Pnt2d(at.X() + 0.5 * turn * angle, in ? at.Y() : poles(3).Y());
                add(new Geom2d_BezierCurve(poles));
                at = poles(3);
            }
        };
        straight(flatIn, 0.0);
        fade(fadeIn, true);
        straight(std::abs(around), rise);
        fade(fadeOut, false);
        straight(flatOut, 0.0);
        return wire.Wire();
    }
    const Handle(Geom2d_Line) line = new Geom2d_Line(gp_Pnt2d(0.0, 0.0), gp_Dir2d(around, along));
    const double length = std::hypot(around, along);
    const int pieces = isDivided ? std::max(1, static_cast<int>(std::ceil(helix.turns - 1.0e-6))) : 1;
    BRepBuilderAPI_MakeWire wire;
    for (int i = 0; i < pieces; ++i) {
        const TopoDS_Edge edge =
            BRepBuilderAPI_MakeEdge(line, surface, length * i / pieces, length * (i + 1) / pieces).Edge();
        BRepLib::BuildCurves3d(edge);
        wire.Add(edge);
    }
    return wire.Wire();
}

/// A line that winds outwards from the X axis of `frame`, in its XY plane.
TopoDS_Wire MakeSpiral(const gp_Ax3& frame, double radius, const HelixSpec& helix) {
    constexpr int kPerTurn = 36;
    const int count = std::max(8, static_cast<int>(std::ceil(helix.turns * kPerTurn))) + 1;
    NCollection_Array1<gp_Pnt> points(1, count);
    for (int i = 0; i < count; ++i) {
        const double turns = helix.turns * i / (count - 1);
        const double angle = kTurn * turns * (helix.leftHanded ? -1.0 : 1.0);
        const double r = radius + helix.pitch * turns;
        points(i + 1) = frame.Location().Translated(gp_Vec(frame.XDirection()) * (r * std::cos(angle)) +
                                                    gp_Vec(frame.YDirection()) * (r * std::sin(angle)));
    }
    const GeomAPI_PointsToBSpline curve(points, 3, 8, GeomAbs_C2, 1.0e-5);
    return BRepBuilderAPI_MakeWire(BRepBuilderAPI_MakeEdge(curve.Curve()).Edge()).Wire();
}

/// The rise after `degrees` from a flat end.
double RiseFromEnd(const HelixSpec& helix, const HelixSpec::FlatEnd& end, double degrees) {
    const double fading = std::clamp(degrees - end.flatDegrees, 0.0, end.fadeDegrees);
    const double rest = std::max(0.0, degrees - end.flatDegrees - end.fadeDegrees);
    const double faded = end.fadeDegrees > 0.0 ? 0.5 * fading * fading / end.fadeDegrees : 0.0;
    return std::abs(helix.pitch) * (faded + rest) / 360.0;
}

Out SweepAround(const TopoDS_Wire& section, const TopoDS_Wire& helix, const gp_Dir& axis) {
    const char* failed = "The profile could not be wound around the axis";
    BRepOffsetAPI_MakePipeShell pipe(helix);
    pipe.SetMode(axis); // Keeps the profile upright towards the axis.
    pipe.Add(section, false, false);
    if (!pipe.IsReady()) {
        return Out::Failure(failed);
    }
    pipe.Build();
    if (!pipe.IsDone() || !pipe.MakeSolid() || pipe.Shape().ShapeType() != TopAbs_SOLID) {
        return Out::Failure(failed);
    }
    TopoDS_Solid solid = TopoDS::Solid(pipe.Shape());
    BRepLib::OrientClosedSolid(solid);
    return BRepCheck_Analyzer(solid, true).IsValid() ? Out::Success(WrapShape(solid)) : Out::Failure(failed);
}

/// Marks the edges where one turn of a divided helix goes on into the next: one surface to the eye, so
/// that nothing draws a line there.
void MarkContinuedTurns(const Shape& winding) {
    const TopoDS_Shape& shape = UnwrapShape(winding);
    BRepLib::EncodeRegularity(shape, 1.0e-3);
    NCollection_IndexedDataMap<TopoDS_Shape, NCollection_List<TopoDS_Shape>, TopTools_ShapeMapHasher> facesOf;
    TopExp::MapShapesAndAncestors(shape, TopAbs_EDGE, TopAbs_FACE, facesOf);
    const BRep_Builder builder;
    for (int i = 1; i <= facesOf.Extent(); ++i) {
        const TopoDS_Edge edge = TopoDS::Edge(facesOf.FindKey(i));
        const auto& faces = facesOf(i);
        if (faces.Extent() == 2 && BRep_Tool::MaxContinuity(edge) != GeomAbs_C0) {
            builder.Continuity(edge, TopoDS::Face(faces.First()), TopoDS::Face(faces.Last()), GeomAbs_CN);
        }
    }
}

} // namespace

Result<Shape> SweepHelix(const Shape& faces, const HelixSpec& helix) {
    return Guarded("The coil could not be built", [&]() -> Out {
        if (std::abs(helix.pitch) < 1.0e-6 || helix.turns < 1.0e-3) {
            return Out::Failure("A coil needs a pitch and a number of turns");
        }
        if (helix.turns > 1000.0 || std::abs(helix.taperDegrees) >= 89.0) {
            return Out::Failure("A coil can have at most 1000 turns and a taper below 89 degrees");
        }
        gp_Dir up = ToDirection(helix.axis.direction);
        if (helix.pitch < 0.0 && !helix.spiral) {
            up.Reverse();
        }
        const gp_Lin axis(ToPoint(helix.axis.origin), up);
        std::vector<Shape> solids;
        const ShapeMap all = SubShapes(UnwrapShape(faces), TopAbs_FACE);
        for (int i = 1; i <= all.Extent(); ++i) {
            const TopoDS_Face face = TopoDS::Face(all.FindKey(i));
            GProp_GProps props;
            BRepGProp::SurfaceProperties(face, props);
            const gp_Pnt center = props.CentreOfMass();
            const double radius = axis.Distance(center);
            const gp_Pnt foot =
                axis.Location().Translated(gp_Vec(up) * gp_Vec(axis.Location(), center).Dot(gp_Vec(up)));
            if (radius < 1.0e-6) {
                return Out::Failure("The axis of a coil must lie beside the profile");
            }
            const gp_Ax3 frame(foot, up, gp_Dir(gp_Vec(foot, center)));
            gp_Trsf local;
            local.SetTransformation(frame);
            Bnd_Box box;
            BRepBndLib::AddOptimal(BRepBuilderAPI_Transform(face, local, true).Shape(), box, false, false);
            if (box.CornerMin().X() < 1.0e-6) {
                return Out::Failure("The axis of a coil must lie beside the profile");
            }
            const auto runInto = [] { return Out::Failure("The pitch is smaller than the profile, so the turns would run into each other"); };
            if (helix.spiral) {
                if (helix.turns > 1.0 && box.CornerMax().X() - box.CornerMin().X() > std::abs(helix.pitch) - 1.0e-6) {
                    return runInto();
                }
                if (box.CornerMin().X() + std::min(0.0, helix.pitch * helix.turns) < 1.0e-6) {
                    return Out::Failure("The coil runs into its axis. Use fewer turns or a smaller pitch");
                }
            }
            const double tall = box.CornerMax().Z() - box.CornerMin().Z();
            const double degrees = 360.0 * helix.turns + helix.start.fadeDegrees + helix.start.flatDegrees +
                                   helix.end.fadeDegrees + helix.end.flatDegrees;
            for (const auto* flat : {&helix.start, &helix.end}) {
                if (flat->fadeDegrees < 0.0 || flat->flatDegrees < 0.0) {
                    return Out::Failure("The angles of a flat end cannot be negative");
                }
                if (flat->fadeDegrees + flat->flatDegrees > 0.0 && degrees > 360.0 &&
                    RiseFromEnd(helix, *flat, 360.0) < tall - 1.0e-6) {
                    return Out::Failure("The flat end is so long that the next turn runs into it. Use smaller angles or a larger pitch");
                }
            }
            if (!helix.spiral && helix.turns > 1.0 && std::abs(helix.taperDegrees) < 1.0e-9 &&
                box.CornerMax().Z() - box.CornerMin().Z() > std::abs(helix.pitch) - 1.0e-6) {
                return runInto();
            }
            const double inward =
                helix.turns * std::abs(helix.pitch) * std::tan(helix.taperDegrees * std::numbers::pi / 180.0);
            if (box.CornerMin().X() + inward < 1.0e-6) {
                return Out::Failure("The taper makes the coil run into its axis");
            }
            const TopoDS_Wire path = helix.spiral ? MakeSpiral(frame, radius, helix) : MakeHelix(frame, radius, helix, helix.divided);
            const TopoDS_Wire outer = BRepTools::OuterWire(face);
            auto solid = SweepAround(outer, path, up);
            const ShapeMap wires = SubShapes(face, TopAbs_WIRE);
            for (int w = 1; solid && w <= wires.Extent(); ++w) {
                if (!wires.FindKey(w).IsSame(outer)) {
                    const auto hole = SweepAround(TopoDS::Wire(wires.FindKey(w)), path, up);
                    solid = hole ? KernelAdapter::Boolean(solid.value, hole.value, BooleanOp::Cut) : hole;
                }
            }
            if (!solid) {
                return solid;
            }
            solids.push_back(solid.value);
        }
        return UniteSolids(solids);
    });
}

Result<Shape> CutThread(const Shape& body, const ThreadCut& thread, TopologyHistory* history, Shape* groove) {
    return Guarded("The thread could not be cut", [&]() -> Out {
        const auto wall = DescribeCylinderFace(body, thread.faceIndex);
        const auto shape = KernelAdapter::GetFaceSubShape(body, thread.faceIndex);
        if (!wall || !shape) {
            return Out::Failure("Select a cylindrical face, such as a hole or a shaft, for the thread");
        }
        const double radius = wall.value.radius;
        const double pitch = thread.pitch;
        const TopoDS_Face face = TopoDS::Face(UnwrapShape(shape.value));
        const BRepAdaptor_Surface surface(face);
        const bool isHole = surface.Cylinder().Direct() == (face.Orientation() == TopAbs_REVERSED);

        gp_Dir up = ToDirection(wall.value.axis.direction);
        gp_Pnt start = ToPoint(wall.value.axis.origin);
        if (thread.fromFarEnd) {
            start.Translate(gp_Vec(up) * wall.value.length);
            up.Reverse();
        }
        // The ISO 68-1 profile: 60 degrees, with flats of 1/8 pitch at the crest and 1/4 at the root.
        const double depth = 0.625 * std::sqrt(3.0) / 2.0 * pitch;
        const double over = 0.05 * pitch; // Past the surface, so that the cut leaves no skin.
        const double lean = std::tan(std::numbers::pi / 6.0);
        const double out = isHole ? 1.0 : -1.0;
        const double wide = 0.5 * (7.0 / 8.0) * pitch + over * lean;
        const double narrow = 0.125 * pitch;
        if (!isHole && radius - depth < 0.1 * radius) {
            return Out::Failure("The thread pitch does not fit the diameter of the face");
        }

        // Runs one turn past both ends, and is then cut off there.
        HelixSpec helix;
        helix.pitch = pitch;
        helix.turns = (thread.before + thread.length + thread.after) / pitch + 2.0;
        helix.leftHanded = thread.leftHanded;
        const double surfaceSide = radius - out * over;
        const double rootSide = radius + out * depth;
        const gp_Pnt first = start.Translated(gp_Vec(up) * -thread.before);
        const TopoDS_Shape limits =
            BRepPrimAPI_MakeCylinder(gp_Ax2(first, up), radius + 2.0 * pitch, thread.before + thread.length + thread.after).Shape();
        // The area of the groove below the surface, times the way that its center travels.
        const double centroid = radius + out * depth * (wide + 2.0 * narrow) / (3.0 * (wide + narrow));
        const double expected =
            depth * (7.0 / 16.0 * pitch + narrow) * kTurn * centroid * thread.length / pitch;
        const double most = expected * (1.0 + (thread.before + thread.after) / thread.length); // A chamfer has less to cut.

        // Slots across the wall, as in a castle nut, leave less to cut.
        GProp_GProps area;
        BRepGProp::SurfaceProperties(face, area);
        const double share = std::min(1.0, area.Mass() / (kTurn * radius * wall.value.length));
        const double least = expected * (share > 0.999 ? 0.95 : 0.85 * share);

        // The booleans can go wrong without an error when the groove starts right at the seam of the
        // round face. So check how much was cut, and start somewhere else if that is off.
        const auto before = KernelAdapter::ComputeVolume(body);
        std::string problem = "The thread could not be cut into this face";
        for (const double angle : {0.7, 1.9, 2.8, 3.7, 5.1}) {
            gp_Ax3 frame(first.Translated(gp_Vec(up) * -pitch), up);
            frame.Rotate(frame.Axis(), angle);
            const gp_Vec x(frame.XDirection());
            const gp_Vec z(up);
            const auto corner = [&](double fromAxis, double height) {
                return frame.Location().Translated(x * fromAxis + z * height);
            };
            BRepBuilderAPI_MakePolygon section(corner(surfaceSide, -wide), corner(rootSide, -narrow),
                                               corner(rootSide, narrow), corner(surfaceSide, wide), true);
            // Open CASCADE makes wrong triangles for some faces that wind around many times, and booleans
            // with them are slow or fail. So every turn gets faces of its own.
            const auto winding = SweepAround(section.Wire(), MakeHelix(frame, radius, helix, true), up);
            if (!winding) {
                problem = winding.error;
                continue;
            }
            MarkContinuedTurns(winding.value);
            const auto cutter = KernelAdapter::Boolean(winding.value, WrapShape(limits), BooleanOp::Common);
            if (!cutter) {
                continue;
            }
            const auto cut = KernelAdapter::Boolean(body, cutter.value, BooleanOp::Cut, history);
            const auto after = cut ? KernelAdapter::ComputeVolume(cut.value) : before;
            const double gone = before && after ? before.value - after.value : 0.0;
            if (cut && gone > least && gone < 1.05 * most) {
                if (groove != nullptr) {
                    *groove = cutter.value;
                }
                return cut;
            }
        }
        return Out::Failure(problem);
    });
}

Result<Shape> MakeEmboss(const Shape& faces, const Shape& body, int faceIndex, double depth, bool engrave,
                         double taperDegrees) {
    return Guarded("The profile could not be put on this face", [&]() -> Out {
        const ShapeMap profile = SubShapes(UnwrapShape(faces), TopAbs_FACE);
        const auto target = KernelAdapter::GetFaceSubShape(body, faceIndex);
        if (profile.IsEmpty() || !target) {
            return Out::Failure("Select a face for the profile");
        }
        if (depth <= 1.0e-6) {
            return Out::Failure("The depth must be positive");
        }
        const BRepAdaptor_Surface plane(TopoDS::Face(profile.FindKey(1)));
        const gp_Vec normal(plane.Plane().Axis().Direction());
        const gp_Pnt origin = plane.Plane().Location();
        if (std::abs(taperDegrees) > 1.0e-9) {
            const BRepAdaptor_Surface base(TopoDS::Face(UnwrapShape(target.value)));
            if (base.GetType() != GeomAbs_Plane || !gp_Dir(normal).IsParallel(base.Plane().Axis().Direction(), 1.0e-6)) {
                return Out::Failure("Sides that lean need a flat face, with the sketch parallel to it");
            }
            gp_Dir outward = base.Plane().Axis().Direction();
            if (TopoDS::Face(UnwrapShape(target.value)).Orientation() == TopAbs_REVERSED) {
                outward.Reverse();
            }
            if (!base.Plane().Position().Direct()) {
                outward.Reverse();
            }
            gp_Trsf onto; // The profile moves straight onto the face.
            onto.SetTranslation(gp_Vec(outward) * gp_Vec(origin, base.Plane().Location()).Dot(gp_Vec(outward)));
            const TopoDS_Shape flat = BRepBuilderAPI_Transform(UnwrapShape(faces), onto, true).Shape();
            const gp_Vec way = gp_Vec(outward) * (engrave ? -depth : depth);
            return ExtrudeTapered(WrapShape(flat), {way.X(), way.Y(), way.Z()}, taperDegrees);
        }
        const auto layer = KernelAdapter::ThickenSurface(target.value, engrave ? -depth : depth);
        if (!layer) {
            return Out::Failure("The depth does not fit the curve of this face");
        }
        Bnd_Box box;
        BRepBndLib::Add(UnwrapShape(faces), box);
        BRepBndLib::Add(UnwrapShape(layer.value), box);
        const double reach = std::sqrt(box.SquareExtent()) + 1.0;
        gp_Trsf back;
        back.SetTranslation(normal * -reach);
        const TopoDS_Shape far = BRepBuilderAPI_Transform(UnwrapShape(faces), back, true).Shape();
        const auto column = UniteSolids({WrapShape(BRepPrimAPI_MakePrism(far, normal * (2.0 * reach)).Shape())});
        const auto met = column ? KernelAdapter::Boolean(column.value, layer.value, BooleanOp::Common) : column;
        if (!met) {
            return met;
        }

        // A round face can be met twice, at its front and at its back.
        const TopoDS_Face face = TopoDS::Face(UnwrapShape(target.value));
        const Handle(Geom_Surface) surface = BRep_Tool::Surface(face);
        struct Side {
            std::vector<Shape> pieces;
            double distance = 0.0; // Sum over the pieces, along the normal
        };
        Side towards;
        Side away;
        const ShapeMap solids = SubShapes(UnwrapShape(met.value), TopAbs_SOLID);
        for (int i = 1; i <= solids.Extent(); ++i) {
            GProp_GProps props;
            BRepGProp::VolumeProperties(solids.FindKey(i), props);
            const GeomAPI_ProjectPointOnSurf foot(props.CentreOfMass(), surface);
            double u = 0.0;
            double v = 0.0;
            foot.LowerDistanceParameters(u, v);
            GeomLProp_SLProps at(surface, u, v, 1, 1.0e-6);
            gp_Vec outward(at.Normal());
            if (face.Orientation() == TopAbs_REVERSED) {
                outward.Reverse();
            }
            Side& side = outward.Dot(normal) >= 0.0 ? towards : away;
            side.pieces.push_back(WrapShape(solids.FindKey(i)));
            side.distance += std::abs(gp_Vec(origin, props.CentreOfMass()).Dot(normal));
        }
        const auto mean = [](const Side& side) { return side.distance / static_cast<double>(side.pieces.size()); };
        if (towards.pieces.empty() && away.pieces.empty()) {
            return Out::Failure("The profile does not lie over this face");
        }
        const bool useAway = towards.pieces.empty() ||
                             (!away.pieces.empty() && mean(away) < mean(towards) - 1.0e-6);
        return UniteSolids(useAway ? away.pieces : towards.pieces);
    });
}

} // namespace spark3d::kernel
