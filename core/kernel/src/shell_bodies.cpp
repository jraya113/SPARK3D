#include "shell_bodies.hpp"

#include "kernel_helpers.hpp"
#include "spark3d/kernel/face_order.hpp"
#include "spark3d/kernel/library_faults.hpp"
#include "steady_order.hpp"
#include "topology_tracker.hpp"
#include "wall_check.hpp"

#include <BRepAlgoAPI_Cut.hxx>
#include <BRepBuilderAPI_MakeSolid.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepOffsetAPI_MakeThickSolid.hxx>
#include <NCollection_IndexedDataMap.hxx>
#include <NCollection_Map.hxx>
#include <Standard_Failure.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp.hxx>
#include <TopoDS.hxx>

#include <algorithm>
#include <cmath>
#include <cstddef>

namespace spark3d::kernel::detail {

namespace {

constexpr double kOffsetTolerance = 1.0e-4;

/// The closed surface at this distance from the body, as a solid. Null when the library cannot make it.
TopoDS_Shape OffsetSolid(const TopoDS_Shape& body, double distance) {
    // Rounded edges crash the library for some bodies. Sharp ones can work there.
    for (const GeomAbs_JoinType join : {GeomAbs_Arc, GeomAbs_Intersection}) {
        try {
            BRepOffsetAPI_MakeThickSolid builder;
            GuardLibrary([&] {
                builder.MakeThickSolidByJoin(body, ShapeList(), distance, kOffsetTolerance, BRepOffset_Skin, false, false, join);
                builder.Build();
            });
            TopoDS_Shape made = builder.IsDone() ? OffsetInSteadyOrder(body, builder) : TopoDS_Shape();
            if (!made.IsNull() && made.ShapeType() == TopAbs_SHELL) {
                made = BRepBuilderAPI_MakeSolid(TopoDS::Shell(made)).Shape();
            }
            // A surface around the body comes out facing inwards. One inside it only does so when the
            // wall is too thick, and is no use then.
            if (!made.IsNull() && distance > 0.0 && VolumeOf(made) < 0.0) {
                made.Reverse();
            }
            if (!made.IsNull() && IsValidTopology(made, false) && VolumeOf(made) > 0.0) {
                return made;
            }
        } catch (const Standard_Failure&) {
            // The next kind of edge may work.
        }
    }
    return {};
}

/// Where a wall is thicker than the body allows, the inside shape turns itself inside out, and can
/// look right again. Its corners then lie too close to the surface.
bool KeepsDistance(const TopoDS_Shape& inside, const TopoDS_Shape& body, double least) {
    ShapeMap shells;
    TopExp::MapShapes(body, TopAbs_SHELL, shells);
    ShapeMap corners;
    TopExp::MapShapes(inside, TopAbs_VERTEX, corners);
    for (int i = 1; i <= corners.Extent(); ++i) {
        for (int s = 1; s <= shells.Extent(); ++s) {
            const BRepExtrema_DistShapeShape between(corners.FindKey(i), shells.FindKey(s));
            if (!between.IsDone() || between.Value() < least - 10.0 * kOffsetTolerance) {
                return false;
            }
        }
    }
    return true;
}

} // namespace

std::optional<MergedBody> MergeFaces(const Shape& body, const std::vector<int>& groups) {
    const TopoDS_Shape& before = UnwrapShape(body);
    ShapeMap faces;
    TopExp::MapShapes(before, TopAbs_FACE, faces);
    NCollection_IndexedDataMap<TopoDS_Shape, ShapeList, TopTools_ShapeMapHasher> neighbours;
    TopExp::MapShapesAndAncestors(before, TopAbs_EDGE, TopAbs_FACE, neighbours);
    const auto groupOf = [&](const TopoDS_Shape& face) { return groups.at(static_cast<std::size_t>(faces.FindIndex(face) - 1)); };
    NCollection_Map<TopoDS_Shape, TopTools_ShapeMapHasher> borders;
    for (int i = 1; i <= neighbours.Extent(); ++i) {
        const ShapeList& around = neighbours(i);
        if (std::any_of(around.begin(), around.end(), [&](const TopoDS_Shape& f) { return groupOf(f) != groupOf(around.First()); })) {
            borders.Add(neighbours.FindKey(i));
        }
    }
    MergedBody out;
    TopologyTracker tracker(before, &out.history);
    const TopoDS_Shape after = UnifyFaces(before, tracker, borders);
    if (SubShapeCount(after, TopAbs_FACE) >= faces.Extent() && SubShapeCount(after, TopAbs_EDGE) >= neighbours.Extent()) {
        return std::nullopt;
    }
    out.shape = WrapShape(after);
    (void)tracker.Finish(Result<Shape>::Success(out.shape));
    return out;
}

std::vector<int> FacesAfter(const MergedBody& merged, const std::vector<int>& faces) {
    std::vector<int> out;
    for (const int face : faces) {
        const auto& images = merged.history.faces.at(static_cast<std::size_t>(face));
        out.insert(out.end(), images.begin(), images.end());
    }
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    return out;
}

Result<Shape> HollowWithoutOpening(const TopoDS_Shape& body, double thickness, TopologyHistory* history) {
    using Out = Result<Shape>;
    const char* const failed = "This body cannot be hollowed out all around with this thickness. Try a thinner wall, or open a face";
    const TopoDS_Shape other = OffsetSolid(body, thickness);
    if (other.IsNull()) {
        return Out::Failure(failed);
    }
    const bool inwards = thickness < 0.0;
    const TopoDS_Shape& outside = inwards ? body : other;
    const TopoDS_Shape& inside = inwards ? other : body;
    if (inwards && !KeepsDistance(inside, body, -thickness)) {
        return Out::Failure(failed);
    }
    TopologyTracker tracker(body, history);
    const TopoDS_Shape walls = RunBoolean<BRepAlgoAPI_Cut>(outside, inside, &tracker);
    const double wanted = VolumeOf(outside) - VolumeOf(inside);
    if (walls.IsNull() || !(wanted > 0.0) || std::abs(VolumeOf(walls) - wanted) > 1.0e-6 * VolumeOf(outside)) {
        return Out::Failure(failed);
    }
    // Around a modeled thread, a part of the room inside can be missing. Older documents keep what they have.
    if (!LibraryFaceOrder::IsOn() && !WallsAreRight(body, {}, walls, thickness)) {
        return Out::Failure(failed);
    }
    return tracker.Finish(CheckResult("HollowSolid", walls));
}

} // namespace spark3d::kernel::detail
