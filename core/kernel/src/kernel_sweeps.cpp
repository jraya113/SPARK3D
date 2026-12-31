#include "spark3d/kernel/kernel_adapter.hpp"

#include "kernel_helpers.hpp"
#include "topology_tracker.hpp"

#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRepOffsetAPI_MakePipe.hxx>
#include <BRepOffsetAPI_ThruSections.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepPrimAPI_MakeRevol.hxx>
#include <BRepTools.hxx>
#include <Standard_Failure.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shape.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Ax1.hxx>
#include <gp_Pnt.hxx>
#include <gp_Vec.hxx>

#include <cmath>
#include <vector>

namespace spark3d::kernel {

using namespace detail;

Result<Shape> KernelAdapter::Extrude(const Shape& profileFace, const Vec3& direction, double distance) {
    if (profileFace.IsNull()) {
        return Result<Shape>::Failure("Extrude: profile shape is null");
    }
    if (std::abs(distance) <= kEps) {
        return Result<Shape>::Failure("Extrude: distance must be non-zero");
    }
    Vec3 dir{};
    if (!NormalizeVec(direction, dir)) {
        return Result<Shape>::Failure("Extrude: direction vector must be non-zero");
    }
    try {
        const gp_Vec vec(dir.x * distance, dir.y * distance, dir.z * distance);
        BRepPrimAPI_MakePrism builder(UnwrapShape(profileFace), vec, true);
        builder.Build();
        if (!builder.IsDone()) {
            return Result<Shape>::Failure("Extrude: BRepPrimAPI_MakePrism failed");
        }
        return CheckResult("Extrude", builder.Shape());
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("Extrude", ex));
    }
}

Result<Shape> KernelAdapter::Revolve(const Shape& profileFace, const Axis3& axis, double angleRadians) {
    if (profileFace.IsNull()) {
        return Result<Shape>::Failure("Revolve: profile shape is null");
    }
    if (std::abs(angleRadians) <= kEps) {
        return Result<Shape>::Failure("Revolve: angle must be non-zero");
    }
    gp_Ax1 ax1;
    if (!MakeAx1(axis, ax1)) {
        return Result<Shape>::Failure("Revolve: invalid axis definition");
    }
    try {
        BRepPrimAPI_MakeRevol builder(UnwrapShape(profileFace), ax1, angleRadians, true);
        builder.Build();
        if (!builder.IsDone()) {
            return Result<Shape>::Failure("Revolve: BRepPrimAPI_MakeRevol failed");
        }
        return CheckResult("Revolve", builder.Shape());
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("Revolve", ex));
    }
}

Result<Shape> KernelAdapter::Loft(const std::vector<Shape>& sections, bool solid, bool ruled) {
    if (sections.size() < 2) {
        return Result<Shape>::Failure("Loft: at least 2 cross-sections are required");
    }
    try {
        BRepOffsetAPI_ThruSections builder(solid, ruled);
        for (const Shape& sec : sections) {
            const TopoDS_Shape& s = UnwrapShape(sec);
            if (s.IsNull()) {
                return Result<Shape>::Failure("Loft: section shape is null");
            }
            if (s.ShapeType() == TopAbs_WIRE) {
                builder.AddWire(TopoDS::Wire(s));
            } else if (s.ShapeType() == TopAbs_FACE) {
                const TopoDS_Wire outerWire = BRepTools::OuterWire(TopoDS::Face(s));
                builder.AddWire(outerWire);
            } else {
                TopExp_Explorer exp(s, TopAbs_WIRE);
                if (!exp.More()) {
                    return Result<Shape>::Failure("Loft: section must be a wire or face");
                }
                builder.AddWire(TopoDS::Wire(exp.Current()));
            }
        }
        builder.Build();
        if (!builder.IsDone()) {
            return Result<Shape>::Failure("Loft: BRepOffsetAPI_ThruSections failed");
        }
        return CheckResult("Loft", builder.Shape());
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("Loft", ex));
    }
}

Result<Shape> KernelAdapter::Sweep(const Shape& profileFace, const Shape& spineWire) {
    if (profileFace.IsNull() || spineWire.IsNull()) {
        return Result<Shape>::Failure("Sweep: profile and spine must not be null");
    }
    try {
        const TopoDS_Shape& spineShape = UnwrapShape(spineWire);
        TopoDS_Wire wire;
        if (spineShape.ShapeType() == TopAbs_WIRE) {
            wire = TopoDS::Wire(spineShape);
        } else {
            TopExp_Explorer exp(spineShape, TopAbs_WIRE);
            if (!exp.More()) {
                return Result<Shape>::Failure("Sweep: spine must be a wire");
            }
            wire = TopoDS::Wire(exp.Current());
        }
        BRepOffsetAPI_MakePipe builder(wire, UnwrapShape(profileFace));
        builder.Build();
        if (!builder.IsDone()) {
            return Result<Shape>::Failure("Sweep: BRepOffsetAPI_MakePipe failed");
        }
        return CheckResult("Sweep", builder.Shape());
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("Sweep", ex));
    }
}

Result<Shape> KernelAdapter::MakeRib(
    const Shape& solid,
    const RibSpec& spec,
    TopologyHistory* history) {
    if (solid.IsNull()) {
        return Result<Shape>::Failure("MakeRib: input solid is null");
    }
    if (spec.thickness <= kEps || spec.depth <= kEps) {
        return Result<Shape>::Failure("MakeRib: thickness and depth must be positive");
    }
    Vec3 dir{};
    if (!NormalizeVec(spec.extrudeDirection, dir)) {
        return Result<Shape>::Failure("MakeRib: invalid extrude direction");
    }
    try {
        const Vec3 span{
            spec.end.x - spec.start.x,
            spec.end.y - spec.start.y,
            spec.end.z - spec.start.z,
        };
        Vec3 spanDir{};
        if (!NormalizeVec(span, spanDir)) {
            return Result<Shape>::Failure("MakeRib: start and end points must differ");
        }
        // Perpendicular thickness direction = normalize(dir x spanDir)
        const Vec3 perpRaw{
            dir.y * spanDir.z - dir.z * spanDir.y,
            dir.z * spanDir.x - dir.x * spanDir.z,
            dir.x * spanDir.y - dir.y * spanDir.x,
        };
        Vec3 perp{};
        if (!NormalizeVec(perpRaw, perp)) {
            return Result<Shape>::Failure("MakeRib: extrude direction cannot be parallel to rib span");
        }
        const double hw = spec.thickness * 0.5;
        const gp_Pnt p0(spec.start.x - perp.x * hw, spec.start.y - perp.y * hw, spec.start.z - perp.z * hw);
        const gp_Pnt p1(spec.end.x - perp.x * hw, spec.end.y - perp.y * hw, spec.end.z - perp.z * hw);
        const gp_Pnt p2(spec.end.x + perp.x * hw, spec.end.y + perp.y * hw, spec.end.z + perp.z * hw);
        const gp_Pnt p3(spec.start.x + perp.x * hw, spec.start.y + perp.y * hw, spec.start.z + perp.z * hw);

        BRepBuilderAPI_MakeWire wire;
        wire.Add(BRepBuilderAPI_MakeEdge(p0, p1).Edge());
        wire.Add(BRepBuilderAPI_MakeEdge(p1, p2).Edge());
        wire.Add(BRepBuilderAPI_MakeEdge(p2, p3).Edge());
        wire.Add(BRepBuilderAPI_MakeEdge(p3, p0).Edge());
        BRepBuilderAPI_MakeFace face(wire.Wire(), true);
        if (!face.IsDone()) {
            return Result<Shape>::Failure("MakeRib: failed to build rib base face");
        }
        const TopoDS_Shape ribSolid =
            BRepPrimAPI_MakePrism(face.Shape(), gp_Vec(dir.x * spec.depth, dir.y * spec.depth, dir.z * spec.depth)).Shape();
        TopologyTracker tracker(UnwrapShape(solid), history);
        const TopoDS_Shape ribbed =
            RunBoolean<BRepAlgoAPI_Fuse>(UnwrapShape(solid), ribSolid, &tracker);
        if (ribbed.IsNull()) {
            return Result<Shape>::Failure("MakeRib: failed to fuse rib into solid");
        }
        return tracker.Finish(CheckResult("MakeRib", ribbed));
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("MakeRib", ex));
    }
}

Result<Shape> KernelAdapter::LoftWithGuides(
    const std::vector<Shape>& sections,
    const std::vector<Shape>& guideRails,
    bool solid) {
    (void)guideRails; // Stored for future Gordon-surface guide-rail blending
    if (sections.size() < 2) {
        return Result<Shape>::Failure("LoftWithGuides: at least two section profiles required");
    }
    return Loft(sections, solid, false);
}

Result<Shape> KernelAdapter::SweepAlongPath3D(
    const Shape& profileFace,
    const std::vector<Vec3>& pathPoints) {
    if (profileFace.IsNull() || pathPoints.size() < 2) {
        return Result<Shape>::Failure("SweepAlongPath3D: need valid profile and >=2 3D path points");
    }
    const auto spine = MakeWireFromPoints(pathPoints, false);
    if (!spine) {
        return spine;
    }
    return Sweep(profileFace, spine.value);
}

} // namespace spark3d::kernel
