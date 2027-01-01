#include "spark3d/kernel/body_cut.hpp"

#include "kernel_helpers.hpp"
#include "occt_helpers.hpp"
#include "steady_order.hpp"

#include "spark3d/kernel/library_faults.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <BRepAdaptor_Surface.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepClass3d_SolidClassifier.hxx>
#include <BRepGProp.hxx>
#include <BRepOffsetAPI_MakeOffsetShape.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <GProp_PrincipalProps.hxx>
#include <IntCurvesFace_ShapeIntersector.hxx>
#include <TopoDS.hxx>
#include <gp_Ax2.hxx>
#include <gp_Cylinder.hxx>
#include <gp_Lin.hxx>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <iterator>
#include <numbers>
#include <optional>
#include <utility>

namespace spark3d::kernel {

namespace {

constexpr double kLeastVolume = 1.0e-6;

Bnd_Box BoxOf(const Shape& shape) {
    Bnd_Box box;
    BRepBndLib::Add(UnwrapShape(shape), box);
    box.Enlarge(1.0e-4);
    return box;
}

/// A place within the material of a solid, away from its faces.
std::optional<gp_Pnt> PointInside(const Shape& solid) {
    constexpr int kRows = 3;
    std::vector<gp_Pnt> places;
    for (int face = 0; face < SubShapes(UnwrapShape(solid), TopAbs_FACE).Extent() && places.size() < 60; ++face) {
        for (const SurfacePlace& place : KernelAdapter::SampleFace(solid, face, kRows)) {
            places.push_back(ToPoint(place.at));
        }
    }
    BRepClass3d_SolidClassifier classifier(UnwrapShape(solid));
    for (std::size_t i = 0; i < places.size(); ++i) {
        for (std::size_t j = places.size(); --j > i;) {
            const gp_Pnt middle((places[i].XYZ() + places[j].XYZ()) * 0.5);
            classifier.Perform(middle, 1.0e-4);
            if (classifier.State() == TopAbs_IN) {
                return middle;
            }
        }
    }
    return std::nullopt;
}

/// The ways that the openings of a part probably go: its main axes, those of its round faces, and some between them.
std::vector<gp_Dir> WaysThrough(const TopoDS_Shape& part) {
    std::vector<gp_Dir> ways;
    GProp_GProps mass;
    BRepGProp::VolumeProperties(part, mass);
    const auto axes = mass.PrincipalProperties();
    for (const auto& axis : {axes.FirstAxisOfInertia(), axes.SecondAxisOfInertia(), axes.ThirdAxisOfInertia()}) {
        ways.emplace_back(axis);
    }
    const ShapeMap faces = SubShapes(part, TopAbs_FACE);
    for (int i = 1; i <= faces.Extent(); ++i) {
        const BRepAdaptor_Surface surface(TopoDS::Face(faces(i)));
        if (surface.GetType() == GeomAbs_Cylinder) {
            const gp_Dir axis = surface.Cylinder().Axis().Direction();
            if (std::ranges::none_of(ways, [&axis](const gp_Dir& known) { return known.IsParallel(axis, 1.0e-3); })) {
                ways.push_back(axis);
            }
        }
    }
    // Spread evenly over half of a ball
    constexpr int kBetween = 40;
    for (int i = 0; i < kBetween; ++i) {
        const double z = (i + 0.5) / kBetween;
        const double turn = i * std::numbers::pi * (3.0 - std::sqrt(5.0));
        const double radius = std::sqrt(1.0 - z * z);
        ways.emplace_back(radius * std::cos(turn), radius * std::sin(turn), z);
    }
    return ways;
}

/// Whether `part` goes all the way around a point, as a tube does around what is inside it.
bool GoesAround(IntCurvesFace_ShapeIntersector& part, const std::vector<gp_Dir>& ways, const gp_Pnt& point) {
    constexpr int kRays = 24;
    return std::ranges::any_of(ways, [&](const gp_Dir& way) {
        const gp_Ax2 across(point, way);
        for (int i = 0; i < kRays; ++i) {
            const double turn = 2.0 * std::numbers::pi * i / kRays;
            const gp_Dir ray(gp_Vec(across.XDirection()) * std::cos(turn) + gp_Vec(across.YDirection()) * std::sin(turn));
            part.PerformNearest(gp_Lin(point, ray), 0.0, RealLast());
            if (!part.IsDone() || part.NbPnt() == 0) {
                return false;
            }
        }
        return true;
    });
}

Result<Shape> Grown(const Shape& tool, double clearance) {
    using Out = Result<Shape>;
    const char* failure = "The space around a cutting part cannot be made. Try a clearance of 0";
    std::vector<Shape> grown;
    for (const auto& solid : SolidsIn(tool)) {
        const TopoDS_Shape copy = BRepBuilderAPI_Copy(UnwrapShape(solid)).Shape();
        BRepOffsetAPI_MakeOffsetShape offset;
        GuardLibrary([&] { offset.PerformByJoin(copy, clearance, 1.0e-4, BRepOffset_Skin, false, false, GeomAbs_Intersection); });
        if (!offset.IsDone() || offset.Shape().IsNull()) {
            return Out::Failure(failure);
        }
        const auto solids = SolidsIn(WrapShape(detail::OffsetInSteadyOrder(copy, offset)));
        if (solids.size() != 1 || !BRepCheck_Analyzer(UnwrapShape(solids.front())).IsValid() ||
            detail::VolumeOf(UnwrapShape(solids.front())) <= detail::VolumeOf(copy)) {
            return Out::Failure(failure);
        }
        grown.push_back(solids.front());
    }
    return UniteSolids(grown);
}

/// The loose pieces of the body that the tool goes around, such as the plug that a tube cuts out.
std::vector<Shape> PlugsOf(const Shape& body, const Shape& tool) {
    std::vector<Shape> plugs;
    const auto rest = KernelAdapter::Boolean(body, tool, BooleanOp::Cut);
    auto pieces = rest ? SolidsIn(rest.value) : std::vector<Shape>(); // If it fails, the cut itself says what is wrong.
    if (pieces.size() < 2) {
        return plugs;
    }
    // The largest one is the body itself.
    pieces.erase(std::ranges::max_element(pieces, {}, [](const Shape& piece) { return detail::VolumeOf(UnwrapShape(piece)); }));
    IntCurvesFace_ShapeIntersector part;
    part.Load(UnwrapShape(tool), 1.0e-6);
    const auto ways = WaysThrough(UnwrapShape(tool));
    std::ranges::copy_if(pieces, std::back_inserter(plugs), [&](const Shape& piece) {
        const auto point = PointInside(piece);
        return point && GoesAround(part, ways, *point);
    });
    return plugs;
}

} // namespace

Result<PassageCut> CutPassages(const Shape& body, const std::vector<Shape>& tools, double clearance) {
    using Out = Result<PassageCut>;
    if (clearance < 0.0) {
        return Out::Failure("The clearance cannot be below 0");
    }
    if (body.IsNull() || IsMesh(body) || std::ranges::any_of(tools, [](const Shape& tool) { return tool.IsNull() || IsMesh(tool); })) {
        return Out::Failure("Only solids can be cut and cut others, not meshes");
    }
    return Guarded("The parts could not be cut", [&]() -> Out {
        std::vector<Shape> cutters;
        for (const auto& tool : tools) {
            auto box = BoxOf(tool);
            box.Enlarge(2.0 * clearance); // Sharp corners go further than the faces.
            if (box.IsOut(BoxOf(body))) {
                continue;
            }
            const auto wide = clearance > 0.0 ? Grown(tool, clearance) : Result<Shape>::Success(tool);
            if (!wide) {
                return Out::Failure(wide.error);
            }
            const auto common = KernelAdapter::Boolean(body, wide.value, BooleanOp::Common);
            if (!common || detail::VolumeOf(UnwrapShape(common.value)) < kLeastVolume) {
                continue;
            }
            cutters.push_back(wide.value);
            std::ranges::move(PlugsOf(body, wide.value), std::back_inserter(cutters));
        }
        PassageCut out;
        if (cutters.empty()) {
            return Out::Success(std::move(out));
        }
        const auto cutter = cutters.size() == 1 ? Result<Shape>::Success(cutters.front()) : UniteSolids(cutters);
        if (!cutter) {
            return Out::Failure(cutter.error);
        }
        auto left = KernelAdapter::Boolean(body, cutter.value, BooleanOp::Cut, &out.history);
        if (!left) {
            return Out::Failure(left.error);
        }
        if (detail::VolumeOf(UnwrapShape(left.value)) < kLeastVolume) {
            return Out::Failure("A cutting part would leave nothing of a part that it cuts");
        }
        out.shape = std::move(left.value);
        out.met = true;
        return Out::Success(std::move(out));
    });
}

} // namespace spark3d::kernel
