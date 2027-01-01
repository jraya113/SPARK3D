#include "spark3d/connect/connect_faces.hpp"

#include "connect_parts.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/library_faults.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/kernel/occt_shape.hpp"

#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepGProp.hxx>
#include <BRepOffsetAPI_MakeOffsetShape.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <GProp_GProps.hxx>
#include <NCollection_IndexedMap.hxx>
#include <NCollection_List.hxx>
#include <ShapeFix_Shape.hxx>
#include <Standard_Failure.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS.hxx>

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <string>
#include <vector>

namespace spark3d::connect::connecting {

namespace {

using Shapes = NCollection_List<TopoDS_Shape>;

/// `loose` is the distance below which two parts count as touching, or 0 for the usual one.
Fused Join(const std::vector<TopoDS_Shape>& parts, double loose) {
    if (parts.empty() || std::any_of(parts.begin(), parts.end(), [](const TopoDS_Shape& part) { return part.IsNull(); })) {
        return {};
    }
    if (parts.size() == 1) {
        return {parts.front(), {}};
    }
    Shapes first;
    Shapes others;
    first.Append(parts.front());
    for (std::size_t i = 1; i < parts.size(); ++i) {
        others.Append(parts[i]);
    }
    BRepAlgoAPI_Fuse fuse;
    fuse.SetArguments(first);
    fuse.SetTools(others);
    fuse.SetRunParallel(false);
    if (loose > 0.0) {
        fuse.SetFuzzyValue(loose);
    }
    fuse.Build();
    if (!fuse.IsDone() || fuse.HasErrors()) {
        return {};
    }
    Fused out{fuse.Shape(), {}};
    NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher> kept;
    TopExp::MapShapes(out.shape, TopAbs_EDGE, kept);
    for (const auto& edge : fuse.SectionEdges()) {
        if (kept.Contains(edge)) { // Some of them end up inside of the body and are gone.
            out.seams.push_back(TopoDS::Edge(edge));
        }
    }
    return out;
}

TopoDS_Shape CutAway(const TopoDS_Shape& shape, const std::vector<TopoDS_Shape>& tools) {
    if (tools.empty()) {
        return shape;
    }
    Shapes first;
    Shapes others;
    first.Append(shape);
    for (const auto& tool : tools) {
        others.Append(tool);
    }
    BRepAlgoAPI_Cut cut;
    cut.SetArguments(first);
    cut.SetTools(others);
    cut.SetRunParallel(false);
    cut.Build();
    return cut.IsDone() && !cut.HasErrors() ? cut.Shape() : TopoDS_Shape();
}

TopoDS_Shape Joined(const std::vector<TopoDS_Shape>& parts, const Plan& plan, ConnectStyle style, const Variant& variant) {
    const auto joined = Join(parts, variant.loose);
    const bool isRound = style == ConnectStyle::SmoothArms || style == ConnectStyle::Chain;
    return isRound && variant.isRounded && !joined.seams.empty() ? Rounded(joined, 0.45 * plan.radius) : joined.shape;
}

/// The body with `distance` around it.
TopoDS_Shape Grown(const Shape& body, double distance) {
    const TopoDS_Shape shape = BRepBuilderAPI_Copy(kernel::OcctShape(body), true, false).Shape();
    if (distance <= 1.0e-6 && !kernel::IsMesh(body)) {
        return shape;
    }
    if (!kernel::IsMesh(body)) {
        try {
            BRepOffsetAPI_MakeOffsetShape offset;
            kernel::GuardLibrary([&] {
                offset.PerformByJoin(shape, distance, 1.0e-3, BRepOffset_Skin, false, false, GeomAbs_Arc);
            });
            if (offset.IsDone() && !offset.Shape().IsNull() && TopExp_Explorer(offset.Shape(), TopAbs_SOLID).More() &&
                BRepCheck_Analyzer(offset.Shape()).IsValid() && VolumeOf(offset.Shape()) > VolumeOf(shape)) {
                return offset.Shape();
            }
        } catch (const Standard_Failure&) {
            // The box below serves instead.
        }
    }
    const auto box = kernel::KernelAdapter::ComputeBoundingBox(body);
    if (!box) {
        return {};
    }
    const auto& b = box.value;
    const Vec3 corner = b.min - Vec3{distance, distance, distance};
    const auto made = kernel::KernelAdapter::MakeBox(b.SizeX() + 2.0 * distance, b.SizeY() + 2.0 * distance, b.SizeZ() + 2.0 * distance, corner);
    return made ? kernel::OcctShape(made.value) : TopoDS_Shape();
}

/// The bodies that have to be cut away from the parts when these are joined: a body with a round part that a
/// foot starts in always, as the foot starts on its axis, and each other one that the parts run into. A foot on a
/// flat face only touches its body, and cutting there would do harm. When such a body has to be cut away all the
/// same, its feet have to start within it: `toSink` gets those that do not yet.
struct Tools {
    std::vector<TopoDS_Shape> shapes;
    bool hasObstacles = false;
    bool isSound = true;
};

Tools ToolsFor(const std::vector<TopoDS_Shape>& parts, const Plan& plan, const std::vector<Shape>& avoid, double clearance, std::vector<std::size_t>& toSink) {
    Tools tools;
    for (const auto& t : plan.terminals) { // A round part keeps its place and its bore.
        if (t.depth > 0.0) {
            const gp_Ax2 axes(ToPoint(t.center - t.xDir * (0.5 * t.height)), ToDirection(t.xDir));
            tools.shapes.push_back(BRepPrimAPI_MakeCylinder(axes, t.depth, t.height).Shape());
        }
    }
    const Samples samples = SamplesOf(parts, plan);
    for (std::size_t b = 0; b < plan.bodies.size(); ++b) {
        if (!Reaches(samples, plan.bodies[b], 0.0)) {
            continue;
        }
        for (std::size_t i = 0; i < plan.terminals.size(); ++i) {
            if (plan.bodyOf[i] == b && plan.terminals[i].depth == 0.0 && plan.sinks[i] == 0.0) {
                toSink.push_back(i);
            }
        }
        tools.shapes.push_back(BRepBuilderAPI_Copy(plan.bodies[b].shape, true, false).Shape());
    }
    for (const auto& body : plan.obstacles) {
        if (Reaches(samples, body, clearance)) {
            const auto grown = Grown(avoid[body.index], clearance);
            tools.isSound = tools.isSound && !grown.IsNull();
            tools.shapes.push_back(grown);
            tools.hasObstacles = true;
        }
    }
    return tools;
}

/// What is left of the shape when the bodies have their room.
Result<Shape> Trimmed(const TopoDS_Shape& shape, const Tools& tools, const std::vector<FaceToConnect>& faces) {
    using Out = Result<Shape>;
    TopoDS_Shape largest = LargestSolid(CutAway(shape, tools.shapes));
    if (!largest.IsNull() && !BRepCheck_Analyzer(largest).IsValid()) { // Small faults can often be mended.
        ShapeFix_Shape fix(largest);
        fix.Perform();
        largest = LargestSolid(fix.Shape());
    }
    if (largest.IsNull() || !BRepCheck_Analyzer(largest).IsValid() || VolumeOf(largest) <= 0.0) {
        return Out::Failure(kFailed);
    }
    for (const auto& face : faces) {
        const auto of = kernel::KernelAdapter::GetFaceSubShape(face.body, face.face);
        const BRepExtrema_DistShapeShape distance(largest, kernel::OcctShape(of.value));
        if (!distance.IsDone() || distance.Value() > 1.0e-3) {
            return Out::Failure(tools.hasObstacles ? "The bodies in the way cut this shape apart. Try another one, or a smaller distance" : kFailed);
        }
    }
    return Out::Success(kernel::FromOcctShape(largest));
}

} // namespace

double VolumeOf(const TopoDS_Shape& shape) {
    GProp_GProps properties;
    BRepGProp::VolumeProperties(shape, properties);
    return properties.Mass();
}

} // namespace spark3d::connect::connecting

namespace spark3d::connect {

using namespace connecting;
using kernel::Result;
using kernel::Shape;

Result<Shape> ConnectFaces(const std::vector<FaceToConnect>& faces, const std::vector<Shape>& avoid, const ConnectSpec& spec) {
    using Out = Result<Shape>;
    if (faces.size() < 2) {
        return Out::Failure("Select two or more faces");
    }
    constexpr std::size_t kMostFaces = 100; // Each one takes some MB while the ways are looked for.
    if (faces.size() > kMostFaces) {
        return Out::Failure("Select at most " + std::to_string(kMostFaces) + " faces");
    }
    if (!(spec.clearance >= 0.0 && spec.clearance <= 1.0e6)) {
        return Out::Failure("Enter a distance from 0 to 1000 m");
    }
    // The first proportions look best. The others serve when these give no sound solid.
    constexpr std::size_t kVariants = 4;
    const Variant variants[kVariants] = {{1.0, 1.0, true, 0.0}, {1.12, 1.0, false, 0.0}, {1.0, 0.6, false, 0.0}, {1.25, 0.8, false, 1.0e-5}};
    std::string error = kFailed;
    for (std::size_t tried = 0; tried < kVariants; ++tried) {
        const Variant& variant = variants[tried];
        try {
            auto made = MakePlan(faces, avoid, spec, variant);
            if (!made) {
                return Out::Failure(made.error);
            }
            Plan& plan = made.value;
            std::string reason;
            auto parts = PartsOf(plan, spec.style, reason);
            if (!reason.empty()) {
                return Out::Failure(reason);
            }
            if (parts.empty()) {
                continue;
            }
            std::vector<std::size_t> toSink;
            Tools tools = ToolsFor(parts, plan, avoid, spec.clearance, toSink);
            if (!toSink.empty()) {
                for (const auto i : toSink) { // Deep enough for a clean cut, and less than any wall is thick
                    plan.sinks[i] = 0.03 * plan.terminals[i].reach;
                }
                parts = PartsOf(plan, spec.style, reason); // The same bodies are cut away from these.
                if (parts.empty()) {
                    continue;
                }
            }
            if (!tools.isSound) {
                return Out::Failure("The bodies to avoid cannot be used");
            }
            const TopoDS_Shape shape = Joined(parts, plan, spec.style, variant);
            if (shape.IsNull()) {
                continue;
            }
            auto trimmed = Trimmed(shape, tools, faces);
            if (trimmed) {
                return trimmed;
            }
            error = trimmed.error;
            if (error != kFailed) { // Cut apart by a body: only the last proportions differ enough to help.
                tried = std::max(tried, kVariants - 2);
            }
        } catch (const Standard_Failure&) {
            continue;
        }
    }
    return Out::Failure(error);
}

} // namespace spark3d::connect
