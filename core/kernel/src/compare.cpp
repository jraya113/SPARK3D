#include "spark3d/kernel/compare.hpp"

#include "occt_helpers.hpp"
#include "point_inside.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <BRepAlgoAPI_Common.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepClass3d_SolidClassifier.hxx>
#include <BRepGProp.hxx>
#include <BRep_Tool.hxx>
#include <GProp_GProps.hxx>
#include <NCollection_List.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopoDS.hxx>
#include <gp_Ax3.hxx>
#include <gp_Pln.hxx>

#include <algorithm>
#include <cmath>
#include <numeric>
#include <utility>
#include <vector>

namespace spark3d::kernel {

namespace {

/// Works on copies, because a Boolean operation can raise the tolerances of its arguments.
template <typename Algorithm>
TopoDS_Shape Run(const TopoDS_Shape& object, const TopoDS_Shape& tool, double fuzzy = 0.0) {
    NCollection_List<TopoDS_Shape> objects;
    objects.Append(BRepBuilderAPI_Copy(object).Shape());
    NCollection_List<TopoDS_Shape> tools;
    tools.Append(BRepBuilderAPI_Copy(tool).Shape());
    Algorithm algorithm;
    algorithm.SetArguments(objects);
    algorithm.SetTools(tools);
    if (fuzzy > 0.0) {
        algorithm.SetFuzzyValue(fuzzy);
    }
    algorithm.Build();
    return algorithm.IsDone() ? algorithm.Shape() : TopoDS_Shape();
}

/// Faces closer together than this, in mm, count as the same. Two models of one part differ by about this much after
/// they went through a file.
constexpr double kClose = 1.0e-4;

/// Whether the region is no thicker than faces that count as the same are apart.
bool IsSkin(const DifferentRegion& region) {
    const auto area = KernelAdapter::ComputeSurfaceArea(region.shape);
    return area && region.volume < 0.5 * area.value * kClose;
}

/// Whether the middle of the region lies inside `body`.
bool LiesIn(const Shape& region, const TopoDS_Shape& body) {
    const auto at = PointInside(region);
    return at && BRepClass3d_SolidClassifier(body, *at, kClose).State() == TopAbs_IN;
}

/// The solids of `object` outside `tool`.
Result<std::vector<DifferentRegion>> Outside(const TopoDS_Shape& object, const TopoDS_Shape& tool, double smallest, double fuzzy) {
    using Out = Result<std::vector<DifferentRegion>>;
    const TopoDS_Shape rest = Run<BRepAlgoAPI_Cut>(object, tool, fuzzy);
    if (rest.IsNull()) {
        return Out::Failure("The two bodies could not be compared");
    }
    std::vector<DifferentRegion> regions;
    const ShapeMap solids = SubShapes(rest, TopAbs_SOLID);
    for (int i = 1; i <= solids.Extent(); ++i) {
        DifferentRegion region;
        region.shape = WrapShape(solids(i));
        region.volume = std::abs(KernelAdapter::ComputeVolume(region.shape).value);
        if (region.volume < smallest || IsSkin(region)) {
            continue;
        }
        if (LiesIn(region.shape, tool)) {
            return Out::Failure("The two bodies could not be compared reliably. Their surfaces may almost touch");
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

/// Whether both are the same shape at the same place, face by face. Much faster than a Boolean operation, and most parts
/// of an assembly do not change from one version to the next.
bool AreAlike(const TopoDS_Shape& a, const TopoDS_Shape& b, double volumeA, double volumeB) {
    constexpr double kNear = 1.0e-7;
    const auto same = [](double x, double y) { return std::abs(x - y) <= 1.0e-9 * std::max(std::abs(x), std::abs(y)); };
    if (!same(volumeA, volumeB)) {
        return false;
    }
    for (const auto kind : {TopAbs_SOLID, TopAbs_FACE, TopAbs_EDGE}) {
        if (SubShapes(a, kind).Extent() != SubShapes(b, kind).Extent()) {
            return false;
        }
    }
    const ShapeMap cornersA = SubShapes(a, TopAbs_VERTEX);
    const ShapeMap cornersB = SubShapes(b, TopAbs_VERTEX);
    if (cornersA.Extent() != cornersB.Extent()) {
        return false;
    }
    for (int i = 1; i <= cornersA.Extent(); ++i) {
        if (BRep_Tool::Pnt(TopoDS::Vertex(cornersA(i))).Distance(BRep_Tool::Pnt(TopoDS::Vertex(cornersB(i)))) > kNear) {
            return false;
        }
    }
    const ShapeMap facesA = SubShapes(a, TopAbs_FACE);
    const ShapeMap facesB = SubShapes(b, TopAbs_FACE);
    for (int i = 1; i <= facesA.Extent(); ++i) {
        GProp_GProps ofA;
        GProp_GProps ofB;
        BRepGProp::SurfaceProperties(facesA(i), ofA);
        BRepGProp::SurfaceProperties(facesB(i), ofB);
        if (!same(ofA.Mass(), ofB.Mass()) || ofA.CentreOfMass().Distance(ofB.CentreOfMass()) > kNear * 10.0) {
            return false;
        }
    }
    return true;
}

struct FaceMeasure {
    double area = 0.0;
    gp_Pnt center;
    double around = 0.0; // The length of its edges
};

std::vector<FaceMeasure> MeasureFaces(const TopoDS_Shape& shape) {
    std::vector<FaceMeasure> out;
    const ShapeMap faces = SubShapes(shape, TopAbs_FACE);
    for (int i = 1; i <= faces.Extent(); ++i) {
        GProp_GProps area;
        GProp_GProps length;
        BRepGProp::SurfaceProperties(faces(i), area);
        BRepGProp::LinearProperties(faces(i), length);
        out.push_back({area.Mass(), area.CentreOfMass(), length.Mass()});
    }
    return out;
}

std::vector<gp_Pnt> CornersOf(const TopoDS_Shape& shape) {
    std::vector<gp_Pnt> out;
    const ShapeMap corners = SubShapes(shape, TopAbs_VERTEX);
    for (int i = 1; i <= corners.Extent(); ++i) {
        out.push_back(BRep_Tool::Pnt(TopoDS::Vertex(corners(i))));
    }
    return out;
}

/// Whether each item of `a` has a partner of its own in `b`.
template <typename Item, typename Fits>
bool PairUp(const std::vector<Item>& a, std::vector<Item> b, const Fits& fits) {
    if (a.size() != b.size()) {
        return false;
    }
    for (const auto& item : a) {
        const auto partner = std::find_if(b.begin(), b.end(), [&](const Item& other) { return fits(item, other); });
        if (partner == b.end()) {
            return false;
        }
        b.erase(partner); // The rest keeps its order, so the partner of the next item is usually the first
    }
    return true;
}

/// Whether both have the same faces up to kClose, in any order. A Boolean operation goes wrong between such bodies.
bool AreClose(const TopoDS_Shape& a, const TopoDS_Shape& b) {
    for (const auto kind : {TopAbs_SOLID, TopAbs_FACE, TopAbs_EDGE, TopAbs_VERTEX}) {
        if (SubShapes(a, kind).Extent() != SubShapes(b, kind).Extent()) {
            return false;
        }
    }
    return PairUp(CornersOf(a), CornersOf(b), [](const gp_Pnt& p, const gp_Pnt& q) { return p.Distance(q) < kClose; }) &&
           PairUp(MeasureFaces(a), MeasureFaces(b), [](const FaceMeasure& f, const FaceMeasure& g) {
               return f.center.Distance(g.center) < kClose && std::abs(f.area - g.area) < kClose * f.around;
           });
}

/// Fills in what is missing and extra. `fuzzy` joins faces that lie this close together.
Result<ShapeDifference> FindRegions(const TopoDS_Shape& a, const TopoDS_Shape& b, ShapeDifference difference, double smallest,
                                    double fuzzy) {
    using Out = Result<ShapeDifference>;
    auto missing = Outside(a, b, smallest, fuzzy);
    if (!missing) {
        return Out::Failure(missing.error);
    }
    auto extra = Outside(b, a, smallest, fuzzy);
    if (!extra) {
        return Out::Failure(extra.error);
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
        if (AreAlike(a, b, difference.originalVolume, difference.rebuiltVolume) || AreClose(a, b)) {
            return Out::Success(std::move(difference));
        }
        auto exact = FindRegions(a, b, difference, smallest, 0.0);
        return exact ? exact : FindRegions(a, b, difference, smallest, kClose);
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
