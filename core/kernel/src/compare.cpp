#include "spark3d/kernel/compare.hpp"

#include "occt_helpers.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <BRepAlgoAPI_Common.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <NCollection_List.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <gp_Ax3.hxx>
#include <gp_Pln.hxx>

#include <algorithm>
#include <cmath>
#include <numeric>

namespace spark3d::kernel {

namespace {

/// Works on copies, because a Boolean operation can raise the tolerances of its arguments.
template <typename Algorithm>
TopoDS_Shape Run(const TopoDS_Shape& object, const TopoDS_Shape& tool) {
    NCollection_List<TopoDS_Shape> objects;
    objects.Append(BRepBuilderAPI_Copy(object).Shape());
    NCollection_List<TopoDS_Shape> tools;
    tools.Append(BRepBuilderAPI_Copy(tool).Shape());
    Algorithm algorithm;
    algorithm.SetArguments(objects);
    algorithm.SetTools(tools);
    algorithm.Build();
    return algorithm.IsDone() ? algorithm.Shape() : TopoDS_Shape();
}

/// The solids of `object` outside `tool`.
Result<std::vector<DifferentRegion>> Outside(const TopoDS_Shape& object, const TopoDS_Shape& tool, double smallest) {
    using Out = Result<std::vector<DifferentRegion>>;
    const TopoDS_Shape rest = Run<BRepAlgoAPI_Cut>(object, tool);
    if (rest.IsNull()) {
        return Out::Failure("The two bodies could not be compared");
    }
    std::vector<DifferentRegion> regions;
    const ShapeMap solids = SubShapes(rest, TopAbs_SOLID);
    for (int i = 1; i <= solids.Extent(); ++i) {
        DifferentRegion region;
        region.shape = WrapShape(solids(i));
        region.volume = std::abs(KernelAdapter::ComputeVolume(region.shape).value);
        if (region.volume < smallest) {
            continue;
        }
        region.bounds = KernelAdapter::ComputeBoundingBox(region.shape).value;
        regions.push_back(std::move(region));
    }
    std::sort(regions.begin(), regions.end(), [](const auto& a, const auto& b) { return a.volume > b.volume; });
    return Out::Success(std::move(regions));
}

double Sum(const std::vector<DifferentRegion>& regions) {
    return std::accumulate(regions.begin(), regions.end(), 0.0, [](double sum, const auto& r) { return sum + r.volume; });
}

} // namespace

double ShapeDifference::Match() const noexcept {
    const double either = originalVolume + Sum(extra);
    return either > 0.0 ? std::clamp((originalVolume - Sum(missing)) / either, 0.0, 1.0) : 0.0;
}

Result<ShapeDifference> CompareShapes(const Shape& original, const Shape& rebuilt, double smallest) {
    using Out = Result<ShapeDifference>;
    return Guarded("The two bodies could not be compared", [&]() -> Out {
        const TopoDS_Shape& a = UnwrapShape(original);
        const TopoDS_Shape& b = UnwrapShape(rebuilt);
        if (SubShapes(a, TopAbs_SOLID).IsEmpty() || SubShapes(b, TopAbs_SOLID).IsEmpty()) {
            return Out::Failure("Only solid bodies can be compared");
        }
        ShapeDifference difference;
        difference.originalVolume = KernelAdapter::ComputeVolume(original).value;
        difference.rebuiltVolume = KernelAdapter::ComputeVolume(rebuilt).value;
        auto missing = Outside(a, b, smallest);
        auto extra = Outside(b, a, smallest);
        if (!missing || !extra) {
            return Out::Failure(missing ? extra.error : missing.error);
        }
        difference.missing = std::move(missing.value);
        difference.extra = std::move(extra.value);
        // A Boolean operation can go wrong without saying so. The volumes then do not add up.
        const double expected = difference.originalVolume - Sum(difference.missing) + Sum(difference.extra);
        const double larger = std::max(difference.originalVolume, difference.rebuiltVolume);
        if (std::abs(expected - difference.rebuiltVolume) > std::max(1.0e-3 * larger, 100.0 * smallest)) {
            return Out::Failure("The two bodies could not be compared reliably. Their surfaces may almost touch");
        }
        return Out::Success(std::move(difference));
    });
}

Result<Shape> CrossSection(const Shape& body, const Plane3& plane) {
    using Out = Result<Shape>;
    return Guarded("The body could not be cut", [&]() -> Out {
        const TopoDS_Shape& solid = UnwrapShape(body);
        if (SubShapes(solid, TopAbs_SOLID).IsEmpty()) {
            return Out::Failure("Only a solid body has a cross section");
        }
        const auto box = KernelAdapter::ComputeBoundingBox(body);
        if (!box) {
            return Out::Failure(box.error);
        }
        // Far enough in every direction from the origin of the plane to pass the whole body.
        const auto far = [](double from, double to, double at) { return std::max(std::abs(from - at), std::abs(to - at)); };
        const double reach = 1.0 + std::hypot(far(box.value.min.x, box.value.max.x, plane.origin.x),
                                              far(box.value.min.y, box.value.max.y, plane.origin.y),
                                              far(box.value.min.z, box.value.max.z, plane.origin.z));
        const gp_Pln surface(gp_Ax3(ToPoint(plane.origin), ToDirection(plane.normal), ToDirection(plane.xDir)));
        const TopoDS_Shape sheet = BRepBuilderAPI_MakeFace(surface, -reach, reach, -reach, reach).Shape();
        const TopoDS_Shape cut = Run<BRepAlgoAPI_Common>(sheet, solid);
        if (SubShapes(cut, TopAbs_FACE).IsEmpty()) {
            return Out::Failure("The plane does not cut through the body");
        }
        return Out::Success(WrapShape(cut));
    });
}

} // namespace spark3d::kernel
