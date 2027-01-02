#include "form_steps.hpp"

#include "profile_sketch.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/kernel/occt_shape.hpp"

#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <TopoDS.hxx>
#include <gp_Circ.hxx>

#include <cmath>
#include <memory>
#include <utility>

namespace spark3d::recognition {

using document::FeatureNode;
using document::FeatureType;
namespace param = document::param;

bool FormSteps::AddOrRestore(const std::vector<FeatureNode>& nodes, std::optional<double> volume, const Names& before) {
    if (Add(nodes, volume)) {
        return true;
    }
    Restore(before);
    return false;
}

FeatureNode FormSteps::OutlineOf(const TopoDS_Shape& face, const gp_Dir& normal) {
    kernel::Plane3 plane;
    FeatureNode sketch = SketchAt(PointOn(TopoDS::Edge(SubShapes(face, TopAbs_EDGE).FindKey(1)), 0.3), normal, plane);
    ProfileSketch drawing(plane, Rule());
    drawing.AddFaces(face);
    sketch.sketch = std::make_shared<const document::SketchData>(drawing.Finish());
    return sketch;
}

bool FormSteps::Make(const ShellStep& step, std::optional<double> volume) {
    const auto before = Save();
    FeatureNode f = NewFeature(FeatureType::Shell, "Shell");
    SetBody(f);
    const TopoDS_Shape body = Body();
    const ShapeMap faces = SubShapes(body, TopAbs_FACE);
    const double reach = 1.0e-4 + 3.0 * Rule().slack;
    for (const auto& face : Session().ListFaces(f.targetBodyId)) {
        if (face.info.surfaceType == kernel::FaceSurfaceType::Plane && AreParallel(DirectionOf(face.info.normal), step.normal) &&
            DistanceToSurface(step.at, faces.FindKey(face.currentIndex + 1)) < reach) {
            f.targetFaceIds = {face.id};
        }
    }
    f.parameters = {{param::kThickness, -Rule().Round(step.wall)}};
    if (f.targetFaceIds.empty() || !AddOrRestore({f}, std::nullopt, before)) {
        Restore(before);
        return false;
    }
    if (volume && !HasVolume(Body(), *volume, Rule().slack) && std::abs(CurrentVolume() - *volume) > step.apart) {
        TakeBack(1);
        Restore(before);
        return false;
    }
    ++counts_.shells;
    return true;
}

bool FormSteps::Make(const SweepStep& step, std::optional<double> volume) {
    const auto before = Save();
    kernel::Plane3 plane;
    FeatureNode path = SketchAt(step.start, step.across, plane);
    ProfileSketch line(plane, Rule());
    for (const auto& edge : step.path) {
        static_cast<void>(line.Draw(edge));
    }
    path.sketch = std::make_shared<const document::SketchData>(line.Finish());

    const TopoDS_Edge ring = BRepBuilderAPI_MakeEdge(gp_Circ(gp_Ax2(step.start, step.along), step.radius)).Edge();
    FeatureNode profile = OutlineOf(BRepBuilderAPI_MakeFace(BRepBuilderAPI_MakeWire(ring).Wire(), true).Face(), step.along);

    const bool cut = step.op == kernel::BooleanOp::Cut;
    FeatureNode f = NewFeature(FeatureType::SweepSketch, cut ? "Bore" : "Sweep");
    SetBody(f);
    f.referenceFeatureId = profile.id;
    f.referenceFeatureIds = {path.id};
    f.booleanOp = step.op;
    if (!AddOrRestore({path, profile, f}, volume, before)) {
        return false;
    }
    ++(cut ? counts_.pockets : counts_.sweeps);
    return true;
}

bool FormSteps::Make(const LoftStep& step, std::optional<double> volume) {
    const auto before = Save();
    FeatureNode bottom = OutlineOf(step.bottom, step.direction);
    FeatureNode top = OutlineOf(step.top, step.direction);
    FeatureNode f = NewFeature(FeatureType::LoftSketch, "Loft");
    SetBody(f);
    f.referenceFeatureIds = {bottom.id, top.id};
    f.booleanOp = kernel::BooleanOp::Fuse;
    if (step.startWeight != 0.0 || step.endWeight != 0.0) {
        f.parameters = {{param::kStartWeight, step.startWeight}, {param::kEndWeight, step.endWeight}};
    }
    if (!AddOrRestore({bottom, top, f}, volume, before)) {
        return false;
    }
    ++counts_.lofts;
    return true;
}

bool FormSteps::Make(const CoilStep& step, std::optional<double> volume) {
    const auto before = Save();
    const TopoDS_Edge edge = TopoDS::Edge(SubShapes(step.profile, TopAbs_EDGE).FindKey(1));
    const gp_Vec outwards = gp_Vec(step.axis.Location(), PointOn(edge, 0.3)).Crossed(gp_Vec(step.axis.Direction()));
    kernel::Plane3 plane;
    FeatureNode sketch = SketchAt(step.axis.Location(), gp_Dir(outwards), plane);
    ProfileSketch drawing(plane, Rule());
    drawing.AddFaces(step.profile);
    const Extent reach = ExtentAlong(step.profile, step.axis.Direction());
    gp_Ax1 axis = step.axis;
    axis.SetLocation(axis.Location().Translated(gp_Vec(axis.Direction()) * (reach.low - Along(axis.Direction(), axis.Location()))));
    const int line = drawing.AddAxis(axis, reach.Length());
    sketch.sketch = std::make_shared<const document::SketchData>(drawing.Finish());

    FeatureNode f = NewFeature(FeatureType::Coil, "Coil");
    SetBody(f);
    f.referenceFeatureId = sketch.id;
    f.booleanOp = step.op;
    f.parameters = {{param::kPitch, step.pitch}, {param::kTurns, step.turns}, {param::kLeftHanded, step.leftHanded ? 1.0 : 0.0}, {param::kAxisLine, static_cast<double>(line)}};
    if (!AddOrRestore({sketch, f}, std::nullopt, before)) {
        return false;
    }
    if (volume && std::abs(CurrentVolume() - *volume) > step.apart + 1.0e-6 * *volume) {
        TakeBack(2);
        Restore(before);
        return false;
    }
    ++counts_.coils;
    return true;
}

bool FormSteps::Make(const ThreadStep& step, std::optional<double> volume) {
    const auto before = Save();
    FeatureNode f = NewFeature(FeatureType::Thread, "Thread");
    SetBody(f);
    const kernel::Shape body = kernel::FromOcctShape(Body());
    for (const auto& face : Session().ListFaces(f.targetBodyId)) {
        const auto wall = kernel::DescribeCylinderFace(body, face.currentIndex);
        if (const auto end = EndOfWall(wall, step)) {
            f.targetFaceId = face.id;
            f.parameters = {{param::kPitch, step.pitch},
                            {param::kModeled, 1.0},
                            {param::kFlipped, *end == WallEnd::Far ? 1.0 : 0.0},
                            {param::kLeftHanded, step.leftHanded ? 1.0 : 0.0}};
            if (step.length < wall.value.length - 1.0e-3) { // Otherwise it goes along with the face
                f.parameters[param::kLength] = step.length;
            }
        }
    }
    if (f.targetFaceId.empty() || !AddOrRestore({f}, std::nullopt, before)) {
        Restore(before);
        return false;
    }
    if (volume && std::abs(CurrentVolume() - *volume) > step.apart + 1.0e-6 * *volume) {
        TakeBack(1);
        Restore(before);
        return false;
    }
    ++counts_.coils;
    return true;
}

} // namespace spark3d::recognition
