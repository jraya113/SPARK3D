#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/library_faults.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include "kernel_helpers.hpp"
#include "spark3d/kernel/mass_properties.hpp"
#include "topology_tracker.hpp"

#include <BRepAdaptor_Surface.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Defeaturing.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepAlgoAPI_Section.hxx>
#include <BRepAlgoAPI_Splitter.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepGProp.hxx>
#include <BRepOffsetAPI_MakeOffsetShape.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepTools_ReShape.hxx>
#include <BRep_Builder.hxx>
#include <GProp_GProps.hxx>
#include <Standard_Failure.hxx>
#include <TopAbs_Orientation.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shape.hxx>
#include <gp_Ax1.hxx>
#include <gp_Ax2.hxx>
#include <gp_Cylinder.hxx>
#include <gp_Dir.hxx>
#include <gp_Pnt.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <string>
#include <vector>

namespace spark3d::kernel {

using namespace detail;

namespace {

/// A complete cylindrical wall: a hole, or the outside of a boss.
struct CylinderWall {
    gp_Ax1 axis;
    double radius = 0.0;
    double vMin = 0.0;
    double vMax = 0.0;
    double area = 0.0;
    bool isHole = false;
    std::vector<int> faceIndices;
};

bool IsHoleWall(const TopoDS_Face& face, const gp_Cylinder& cylinder) {
    // The natural normal points away from the axis when the cylinder is right-handed.
    const bool pointsOutward = cylinder.Direct() == (face.Orientation() != TopAbs_REVERSED);
    return !pointsOutward;
}

double FaceArea(const TopoDS_Face& face) {
    GProp_GProps props;
    BRepGProp::SurfaceProperties(face, props);
    return props.Mass();
}

/// Collects every face of `faceMap` on the same wall as `face`. Imported files often
/// split one hole into two half cylinders.
CylinderWall CollectCylinderWall(const ShapeMap& faceMap, const TopoDS_Face& face) {
    const BRepAdaptor_Surface seed(face);
    const gp_Cylinder cylinder = seed.Cylinder();
    CylinderWall wall;
    wall.axis = cylinder.Axis();
    wall.radius = cylinder.Radius();
    wall.vMin = seed.FirstVParameter();
    wall.vMax = seed.LastVParameter();
    wall.isHole = IsHoleWall(face, cylinder);

    constexpr double kTol = 1.0e-6;
    for (int i = 1; i <= faceMap.Extent(); ++i) {
        const TopoDS_Face other = TopoDS::Face(faceMap.FindKey(i));
        const BRepAdaptor_Surface surf(other);
        if (surf.GetType() != GeomAbs_Cylinder) {
            continue;
        }
        const gp_Cylinder c = surf.Cylinder();
        if (std::abs(c.Radius() - wall.radius) > kTol ||
            !c.Axis().IsCoaxial(wall.axis, 1.0e-9, kTol) || IsHoleWall(other, c) != wall.isHole) {
            continue;
        }
        const gp_Vec along(wall.axis.Direction());
        const double base = gp_Vec(wall.axis.Location(), c.Location()).Dot(along);
        const double sign = gp_Vec(c.Axis().Direction()).Dot(along) > 0.0 ? 1.0 : -1.0;
        const double a = base + sign * surf.FirstVParameter();
        const double b = base + sign * surf.LastVParameter();
        if (std::abs(std::min(a, b) - wall.vMin) > kTol ||
            std::abs(std::max(a, b) - wall.vMax) > kTol) {
            continue;
        }
        wall.area += FaceArea(other);
        wall.faceIndices.push_back(i - 1);
    }
    return wall;
}

/// Changes the radius of a hole or boss by adding or removing only the ring between
/// the old and the new wall.
Result<Shape> ResizeCylinderWall(
    const TopoDS_Shape& solid,
    const ShapeMap& faceMap,
    const TopoDS_Face& face,
    double radiusChange,
    TopologyHistory* history) {
    const CylinderWall wall = CollectCylinderWall(faceMap, face);
    const double newRadius = wall.radius + radiusChange;
    if (newRadius <= kEps) {
        return Result<Shape>::Failure("OffsetFace: resulting cylinder radius must be positive");
    }
    const double height = wall.vMax - wall.vMin;
    const double fullArea = 2.0 * std::numbers::pi * wall.radius * height;
    if (std::abs(wall.area - fullArea) > 1.0e-6 * fullArea) {
        return Result<Shape>::Failure(
            "OffsetFace: only complete cylinders with flat ends can be resized, not fillets, "
            "partial cylinders, or walls crossed by other features");
    }

    const gp_Pnt base = wall.axis.Location().Translated(gp_Vec(wall.axis.Direction()) * wall.vMin);
    const gp_Ax2 ax2(base, wall.axis.Direction());
    const TopoDS_Shape oldCylinder = BRepPrimAPI_MakeCylinder(ax2, wall.radius, height).Shape();
    const TopoDS_Shape newCylinder = BRepPrimAPI_MakeCylinder(ax2, newRadius, height).Shape();
    TopologyTracker tracker(solid, history);
    for (TopExp_Explorer it(newCylinder, TopAbs_FACE); it.More(); it.Next()) {
        if (BRepAdaptor_Surface(TopoDS::Face(it.Current())).GetType() == GeomAbs_Cylinder) {
            for (const int index : wall.faceIndices) {
                tracker.SetFace(index, it.Current());
            }
        }
    }
    const bool grows = radiusChange > 0.0;
    const TopoDS_Shape ring = RunBoolean<BRepAlgoAPI_Cut>(
        grows ? newCylinder : oldCylinder, grows ? oldCylinder : newCylinder, &tracker);
    if (ring.IsNull()) {
        return Result<Shape>::Failure("OffsetFace: failed to build the ring between the radii");
    }

    const bool addsMaterial = wall.isHole != grows;
    const TopoDS_Shape resized = addsMaterial
                                     ? RunBoolean<BRepAlgoAPI_Fuse>(solid, ring, &tracker)
                                     : RunBoolean<BRepAlgoAPI_Cut>(solid, ring, &tracker);
    if (resized.IsNull()) {
        return Result<Shape>::Failure("OffsetFace: boolean failed");
    }
    if (CountSolids(resized) == 0) {
        return Result<Shape>::Failure("OffsetFace: the new radius leaves no solid");
    }
    return tracker.Finish(CheckResult("OffsetFace", UnifyFaces(resized, tracker)));
}

} // namespace

Result<Shape> KernelAdapter::PushPullFace(
    const Shape& solid,
    int faceIndex,
    double offsetDistance,
    TopologyHistory* history) {
    if (solid.IsNull()) {
        return Result<Shape>::Failure("PushPullFace: input solid is null");
    }
    if (std::abs(offsetDistance) <= kEps) {
        TopologyTracker tracker(UnwrapShape(solid), history);
        return tracker.Finish(CheckResult(
            "PushPullFace", WorkingCopy(UnwrapShape(solid), &tracker)));
    }
    try {
        ShapeMap faceMap;
        TopExp::MapShapes(UnwrapShape(solid), TopAbs_FACE, faceMap);
        if (faceIndex < 0 || faceIndex >= faceMap.Extent()) {
            return Result<Shape>::Failure(
                "PushPullFace: face index out of range (" + std::to_string(faceIndex) + ")");
        }
        const TopoDS_Face face = TopoDS::Face(faceMap.FindKey(faceIndex + 1));
        TopologyTracker tracker(UnwrapShape(solid), history);
        BRepAdaptor_Surface surf(face);
        if (surf.GetType() != GeomAbs_Plane) {
            // Non-planar fallback via BRepOffsetAPI_MakeOffsetShape on the face.
            BRepOffsetAPI_MakeOffsetShape offsetBuilder;
            GuardLibrary([&] { offsetBuilder.PerformByJoin(face, offsetDistance, 1.0e-4); });
            if (!offsetBuilder.IsDone()) {
                return Result<Shape>::Failure(
                    "PushPullFace: non-planar offset failed for face index " +
                    std::to_string(faceIndex));
            }
            BRepTools_ReShape reshape;
            reshape.Replace(face, offsetBuilder.Shape());
            const TopoDS_Shape reshaped = reshape.Apply(UnwrapShape(solid));
            tracker.Apply(*reshape.History());
            return tracker.Finish(CheckResult("PushPullFace(ReShape)", reshaped));
        }

        // Compute outward unit normal accounting for face orientation.
        gp_Dir nDir = surf.Plane().Axis().Direction();
        if (face.Orientation() == TopAbs_REVERSED) {
            nDir.Reverse();
        }
        const gp_Vec offsetVec(nDir.X() * offsetDistance,
                               nDir.Y() * offsetDistance,
                               nDir.Z() * offsetDistance);

        // Extrude the face along its outward normal (push = fuse, pull = cut).
        BRepPrimAPI_MakePrism prism(WorkingCopy(face), offsetVec, true);
        prism.Build();
        if (!prism.IsDone()) {
            return Result<Shape>::Failure("PushPullFace: failed to extrude face delta");
        }

        tracker.SetFace(faceIndex, prism.LastShape()); // The far end of the prism
        TopoDS_Shape combined;
        if (offsetDistance > 0.0) {
            combined = RunBoolean<BRepAlgoAPI_Fuse>(UnwrapShape(solid), prism.Shape(), &tracker);
            if (combined.IsNull()) {
                return Result<Shape>::Failure("PushPullFace: fuse failed");
            }
        } else {
            combined = RunBoolean<BRepAlgoAPI_Cut>(UnwrapShape(solid), prism.Shape(), &tracker);
            if (combined.IsNull()) {
                return Result<Shape>::Failure("PushPullFace: cut failed");
            }
        }

        // Unify coplanar adjacent faces created by the prism boolean so topology stays clean.
        return tracker.Finish(CheckResult("PushPullFace", UnifyFaces(combined, tracker)));
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("PushPullFace", ex));
    }
}

Result<Shape> KernelAdapter::ReplaceFace(
    const Shape& shape,
    int faceIndex,
    const Shape& replacementFace) {
    if (shape.IsNull() || replacementFace.IsNull()) {
        return Result<Shape>::Failure("ReplaceFace: input shape and replacement must not be null");
    }
    try {
        ShapeMap faceMap;
        TopExp::MapShapes(UnwrapShape(shape), TopAbs_FACE, faceMap);
        if (faceIndex < 0 || faceIndex >= faceMap.Extent()) {
            return Result<Shape>::Failure("ReplaceFace: face index out of range");
        }
        const TopoDS_Shape oldFace = faceMap.FindKey(faceIndex + 1);
        BRepTools_ReShape reshape;
        reshape.Replace(oldFace, UnwrapShape(replacementFace));
        const TopoDS_Shape updated = reshape.Apply(UnwrapShape(shape));
        return CheckResult("ReplaceFace", updated);
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("ReplaceFace", ex));
    }
}

Result<Shape> KernelAdapter::MoveFace(
    const Shape& solid,
    int faceIndex,
    const Vec3& translation,
    TopologyHistory* history) {
    if (solid.IsNull()) {
        return Result<Shape>::Failure("MoveFace: input solid is null");
    }
    const auto faces = EnumerateFaces(solid);
    if (faceIndex < 0 || static_cast<std::size_t>(faceIndex) >= faces.size()) {
        return Result<Shape>::Failure("MoveFace: face index out of range");
    }
    const auto& f = faces[static_cast<std::size_t>(faceIndex)];
    const double proj = translation.x * f.normal.x +
                        translation.y * f.normal.y +
                        translation.z * f.normal.z;
    if (f.surfaceType == FaceSurfaceType::Plane) {
        return PushPullFace(solid, faceIndex, proj, history);
    }
    if (f.surfaceType == FaceSurfaceType::Cylinder) {
        // OffsetFace changes the radius. A hole's normal points at its axis, so moving
        // the wall along that normal makes the radius smaller.
        const TopoDS_Shape face = UnwrapShape(GetFaceSubShape(solid, faceIndex).value);
        const BRepAdaptor_Surface surf(TopoDS::Face(face));
        return OffsetFace(
            solid, faceIndex, IsHoleWall(TopoDS::Face(face), surf.Cylinder()) ? -proj : proj,
            history);
    }
    return OffsetFace(solid, faceIndex, proj, history);
}

Result<Shape> KernelAdapter::RotateFace(
    const Shape& solid,
    int faceIndex,
    const Axis3& axis,
    double angleDegrees,
    TopologyHistory* history) {
    if (solid.IsNull()) {
        return Result<Shape>::Failure("RotateFace: input solid is null");
    }
    Vec3 d{};
    if (!NormalizeVec(axis.direction, d)) {
        return Result<Shape>::Failure("RotateFace: invalid rotation axis");
    }
    const auto faces = EnumerateFaces(solid);
    if (faceIndex >= 0 && static_cast<std::size_t>(faceIndex) < faces.size()) {
        const auto& f = faces[static_cast<std::size_t>(faceIndex)];
        const Vec3& n = f.normal;
        const auto dot = [](const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; };
        const Vec3 off{axis.origin.x - f.centroid.x, axis.origin.y - f.centroid.y, axis.origin.z - f.centroid.z};
        constexpr double kInFace = 1.0e-6;
        if (f.surfaceType == FaceSurfaceType::Plane && std::abs(dot(d, n)) < kInFace && std::abs(dot(off, n)) < kInFace) {
            // Turning a flat face about a line in it is a draft that leaves this line where it is.
            // The faces around it grow or shrink to meet the new plane.
            DraftSpec spec;
            spec.faceIndices = {faceIndex};
            spec.pullDirection = {d.y * n.z - d.z * n.y, d.z * n.x - d.x * n.z, d.x * n.y - d.y * n.x};
            spec.neutralPlane = {axis.origin, spec.pullDirection, d};
            spec.angleDegrees = angleDegrees;
            return ApplyDraft(solid, spec, history);
        }
    }
    try {
        ShapeMap faceMap;
        TopExp::MapShapes(UnwrapShape(solid), TopAbs_FACE, faceMap);
        if (faceIndex < 0 || faceIndex >= faceMap.Extent()) {
            return Result<Shape>::Failure("RotateFace: face index out of range");
        }
        const TopoDS_Face oldFace = TopoDS::Face(faceMap.FindKey(faceIndex + 1));
        constexpr double kDegToRad = 3.14159265358979323846 / 180.0;
        gp_Trsf trsf;
        trsf.SetRotation(gp_Ax1(ToPoint(axis.origin), gp_Dir(d.x, d.y, d.z)), angleDegrees * kDegToRad);
        const TopoDS_Shape rotated = BRepBuilderAPI_Transform(oldFace, trsf, true).Shape();

        BRepTools_ReShape reshape;
        reshape.Replace(oldFace, rotated);
        const TopoDS_Shape reshaped = reshape.Apply(UnwrapShape(solid));
        TopologyTracker tracker(UnwrapShape(solid), history);
        tracker.Apply(*reshape.History());
        return tracker.Finish(CheckResult("RotateFace", reshaped));
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("RotateFace", ex));
    }
}

Result<Shape> KernelAdapter::OffsetFace(
    const Shape& solid,
    int faceIndex,
    double offsetDistance,
    TopologyHistory* history) {
    if (solid.IsNull()) {
        return Result<Shape>::Failure("OffsetFace: input solid is null");
    }
    try {
        ShapeMap faceMap;
        TopExp::MapShapes(UnwrapShape(solid), TopAbs_FACE, faceMap);
        if (faceIndex < 0 || faceIndex >= faceMap.Extent()) {
            return Result<Shape>::Failure("OffsetFace: face index out of range");
        }
        const TopoDS_Face face = TopoDS::Face(faceMap.FindKey(faceIndex + 1));
        BRepAdaptor_Surface surf(face);
        if (surf.GetType() == GeomAbs_Plane) {
            return PushPullFace(solid, faceIndex, offsetDistance, history);
        }
        if (surf.GetType() == GeomAbs_Cylinder) {
            return ResizeCylinderWall(UnwrapShape(solid), faceMap, face, offsetDistance, history);
        }
        return Result<Shape>::Failure("OffsetFace: unsupported surface type (use planar or cylindrical face)");
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("OffsetFace", ex));
    }
}

Result<Shape> KernelAdapter::SplitFaces(
    const Shape& body,
    const std::vector<int>& faceIndices,
    const Shape& tool,
    TopologyHistory* history,
    bool marks) {
    if (body.IsNull() || tool.IsNull() || faceIndices.empty()) {
        return Result<Shape>::Failure("Select the faces to split");
    }
    try {
        const TopoDS_Shape& original = UnwrapShape(body);
        ShapeMap faces;
        TopExp::MapShapes(original, TopAbs_FACE, faces);
        TopoDS_Compound chosen;
        BRep_Builder().MakeCompound(chosen);
        for (const int index : faceIndices) {
            if (index < 0 || index >= faces.Extent()) {
                return Result<Shape>::Failure("A face to split does not exist");
            }
            BRep_Builder().Add(chosen, WorkingCopy(faces.FindKey(index + 1)));
        }
        BRepAlgoAPI_Section section(chosen, WorkingCopy(UnwrapShape(tool)), false);
        section.Build();
        const char* kMisses = marks ? "The lines do not lie on the selected faces" : "The cut does not divide the selected faces";
        ShapeMap lines;
        if (section.IsDone()) {
            TopExp::MapShapes(section.Shape(), TopAbs_EDGE, lines);
        }
        if (lines.IsEmpty()) {
            return Result<Shape>::Failure(kMisses);
        }
        TopologyTracker tracker(original, history);
        ShapeList objects;
        objects.Append(WorkingCopy(original, &tracker));
        ShapeList tools;
        for (int i = 1; i <= lines.Extent(); ++i) {
            tools.Append(lines.FindKey(i));
        }
        BRepAlgoAPI_Splitter splitter;
        splitter.SetArguments(objects);
        splitter.SetTools(tools);
        splitter.Build();
        if (!splitter.IsDone()) {
            return Result<Shape>::Failure("The faces could not be split");
        }
        ShapeList arguments = objects;
        for (const TopoDS_Shape& line : tools) {
            arguments.Append(line);
        }
        tracker.Apply(arguments, splitter);
        ShapeMap now;
        TopExp::MapShapes(splitter.Shape(), TopAbs_FACE, now);
        if (marks ? SubShapeCount(splitter.Shape(), TopAbs_EDGE) <= SubShapeCount(original, TopAbs_EDGE) : now.Extent() <= faces.Extent()) {
            return Result<Shape>::Failure(kMisses);
        }
        return tracker.Finish(CheckResult("SplitFaces", splitter.Shape()));
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("SplitFaces", ex));
    }
}

Result<Shape> KernelAdapter::DeleteFaceAndHeal(
    const Shape& solid,
    const std::vector<int>& faceIndices,
    TopologyHistory* history) {
    if (solid.IsNull()) {
        return Result<Shape>::Failure("DeleteFaceAndHeal: input solid is null");
    }
    if (faceIndices.empty()) {
        return Result<Shape>::Failure("DeleteFaceAndHeal: no faces specified");
    }
    try {
        ShapeMap faceMap;
        TopExp::MapShapes(UnwrapShape(solid), TopAbs_FACE, faceMap);

        BRepAlgoAPI_Defeaturing defeat;
        defeat.SetShape(UnwrapShape(solid));
        for (int idx : faceIndices) {
            if (idx < 0 || idx >= faceMap.Extent()) {
                return Result<Shape>::Failure("DeleteFaceAndHeal: face index out of range");
            }
            defeat.AddFaceToRemove(faceMap.FindKey(idx + 1));
        }
        defeat.SetRunParallel(true);
        defeat.Build();
        if (!defeat.IsDone() || defeat.HasErrors()) {
            return Result<Shape>::Failure("The body cannot close where these faces were");
        }
        TopologyTracker tracker(UnwrapShape(solid), history);
        tracker.Apply(*defeat.History());
        return tracker.Finish(CheckResult("DeleteFaceAndHeal", defeat.Shape()));
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("DeleteFaceAndHeal", ex));
    }
}

} // namespace spark3d::kernel
