#include "spark3d/kernel/helical_features.hpp"

#include "occt_helpers.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"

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
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <Geom2d_Line.hxx>
#include <GeomAPI_ProjectPointOnSurf.hxx>
#include <GeomLProp_SLProps.hxx>
#include <Geom_ConicalSurface.hxx>
#include <Geom_CylindricalSurface.hxx>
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
TopoDS_Wire MakeHelix(const gp_Ax3& frame, double radius, const HelixSpec& helix) {
    const double slope = helix.taperDegrees * std::numbers::pi / 180.0;
    const double around = kTurn * helix.turns * (helix.leftHanded ? -1.0 : 1.0);
    const double along = std::abs(helix.pitch) * helix.turns / std::cos(slope);
    Handle(Geom_Surface) surface;
    if (std::abs(slope) < 1.0e-9) {
        surface = new Geom_CylindricalSurface(frame, radius);
    } else {
        surface = new Geom_ConicalSurface(frame, slope, radius);
    }
    const Handle(Geom2d_Line) line = new Geom2d_Line(gp_Pnt2d(0.0, 0.0), gp_Dir2d(around, along));
    const TopoDS_Edge edge =
        BRepBuilderAPI_MakeEdge(line, surface, 0.0, std::hypot(around, along)).Edge();
    BRepLib::BuildCurves3d(edge);
    return BRepBuilderAPI_MakeWire(edge).Wire();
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
        if (helix.pitch < 0.0) {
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
            if (helix.turns > 1.0 && std::abs(helix.taperDegrees) < 1.0e-9 &&
                box.CornerMax().Z() - box.CornerMin().Z() > std::abs(helix.pitch) - 1.0e-6) {
                return Out::Failure("The pitch is smaller than the profile, so the turns would run into "
                                    "each other");
            }
            const double inward =
                helix.turns * std::abs(helix.pitch) * std::tan(helix.taperDegrees * std::numbers::pi / 180.0);
            if (box.CornerMin().X() + inward < 1.0e-6) {
                return Out::Failure("The taper makes the coil run into its axis");
            }
            const TopoDS_Wire path = MakeHelix(frame, radius, helix);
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
        helix.turns = thread.length / pitch + 2.0;
        helix.leftHanded = thread.leftHanded;
        const double surfaceSide = radius - out * over;
        const double rootSide = radius + out * depth;
        const TopoDS_Shape limits =
            BRepPrimAPI_MakeCylinder(gp_Ax2(start, up), radius + 2.0 * pitch, thread.length).Shape();
        // The area of the groove below the surface, times the way that its center travels.
        const double centroid = radius + out * depth * (wide + 2.0 * narrow) / (3.0 * (wide + narrow));
        const double expected =
            depth * (7.0 / 16.0 * pitch + narrow) * kTurn * centroid * thread.length / pitch;

        // The booleans can go wrong without an error when the groove starts right at the seam of the
        // round face. So check how much was cut, and start somewhere else if that is off.
        const auto before = KernelAdapter::ComputeVolume(body);
        std::string problem = "The thread could not be cut into this face";
        for (const double angle : {0.7, 1.9, 2.8, 3.7, 5.1}) {
            gp_Ax3 frame(start.Translated(gp_Vec(up) * -pitch), up);
            frame.Rotate(frame.Axis(), angle);
            const gp_Vec x(frame.XDirection());
            const gp_Vec z(up);
            const auto corner = [&](double fromAxis, double height) {
                return frame.Location().Translated(x * fromAxis + z * height);
            };
            BRepBuilderAPI_MakePolygon section(corner(surfaceSide, -wide), corner(rootSide, -narrow),
                                               corner(rootSide, narrow), corner(surfaceSide, wide), true);
            const auto winding = SweepAround(section.Wire(), MakeHelix(frame, radius, helix), up);
            if (!winding) {
                problem = winding.error;
                continue;
            }
            const auto cutter = KernelAdapter::Boolean(winding.value, WrapShape(limits), BooleanOp::Common);
            if (!cutter) {
                continue;
            }
            const auto cut = KernelAdapter::Boolean(body, cutter.value, BooleanOp::Cut, history);
            const auto after = cut ? KernelAdapter::ComputeVolume(cut.value) : before;
            if (cut && before && after && std::abs((before.value - after.value) / expected - 1.0) < 0.05) {
                if (groove != nullptr) {
                    *groove = cutter.value;
                }
                return cut;
            }
        }
        return Out::Failure(problem);
    });
}

Result<Shape> MakeEmboss(const Shape& faces, const Shape& body, int faceIndex, double depth, bool engrave) {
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
