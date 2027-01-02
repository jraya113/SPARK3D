#include "open_shells.hpp"

#include "extended_walls.hpp"
#include "kernel_helpers.hpp"
#include "layered_walls.hpp"
#include "prism_walls.hpp"
#include "shell_bodies.hpp"
#include "spark3d/kernel/face_order.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/library_faults.hpp"
#include "steady_order.hpp"
#include "threaded_walls.hpp"
#include "topology_tracker.hpp"
#include "wall_check.hpp"

#include <BRepAdaptor_Surface.hxx>
#include <BRepOffsetAPI_MakeThickSolid.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <NCollection_IndexedDataMap.hxx>
#include <Standard_Failure.hxx>
#include <TopAbs_Orientation.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shell.hxx>
#include <gp_Pnt.hxx>
#include <gp_Vec.hxx>

#include <array>
#include <cmath>
#include <optional>
#include <vector>

namespace spark3d::kernel::detail {

namespace {

/// How the library joins the walls where faces meet.
struct Joining {
    GeomAbs_JoinType corners = GeomAbs_Arc;
    bool cutsAll = false; // Looks for cuts between all walls, not only between neighbours
};

/// True when the faces run into each other smoothly at every edge that two of them share.
bool RunsSmoothly(const TopoDS_Shape& faces) {
    constexpr double kSmooth = 0.02; // Radians, about one degree
    NCollection_IndexedDataMap<TopoDS_Shape, ShapeList, TopTools_ShapeMapHasher> neighbours;
    TopExp::MapShapesAndAncestors(faces, TopAbs_EDGE, TopAbs_FACE, neighbours);
    for (int i = 1; i <= neighbours.Extent(); ++i) {
        const ShapeList& both = neighbours(i);
        const TopoDS_Edge& edge = TopoDS::Edge(neighbours.FindKey(i));
        if (both.Extent() != 2 || BRep_Tool::Degenerated(edge)) {
            continue;
        }
        std::vector<gp_Vec> normals;
        for (const TopoDS_Shape& shape : both) {
            const TopoDS_Face& face = TopoDS::Face(shape);
            double first = 0.0;
            double last = 0.0;
            const auto curve = BRep_Tool::CurveOnSurface(edge, face, first, last);
            if (curve.IsNull()) {
                return false;
            }
            const gp_Pnt2d at = curve->Value(0.5 * (first + last));
            gp_Pnt point;
            gp_Vec along;
            gp_Vec across;
            BRepAdaptor_Surface(face).D1(at.X(), at.Y(), point, along, across);
            gp_Vec normal = along.Crossed(across);
            if (normal.Magnitude() < gp::Resolution()) {
                return false;
            }
            normals.push_back(face.Orientation() == TopAbs_REVERSED ? normal.Reversed() : normal);
        }
        if (normals[0].Angle(normals[1]) > kSmooth) {
            return false;
        }
    }
    return true;
}

TopoDS_Shape RunLibrary(const TopoDS_Shape& body, const ShapeList& open, double thickness, const Joining& how, TimeLimit& limit) {
    try {
        BRepOffsetAPI_MakeThickSolid builder;
        GuardLibrary([&] {
            builder.MakeThickSolidByJoin(body, open, thickness, 1.0e-4, BRepOffset_Skin, how.cutsAll, false, how.corners,
                                         false, limit.Range());
        });
        return builder.IsDone() ? OffsetInSteadyOrder(body, builder) : TopoDS_Shape();
    } catch (const Standard_Failure&) {
        return {};
    }
}

/// The library also makes damaged bodies without a warning, and gives some back as they were.
bool IsHollow(const TopoDS_Shape& body, const ShapeMap& open, const TopoDS_Shape& walls, double thickness, double shareThicker = 0.0) {
    if (walls.IsNull()) {
        return false;
    }
    const double before = VolumeOf(body);
    const double after = VolumeOf(walls);
    if (after <= 0.0 || std::abs(after - before) <= 1.0e-9 * before || (thickness < 0.0 && after > before)) {
        return false;
    }
    return CheckResult("HollowSolid", walls) && WallsAreRight(body, open, walls, thickness, shareThicker);
}

/// Thickens the faces that stay. Works where an open face runs smoothly into the faces around it, which the other way
/// does not, but only without sharp edges.
TopoDS_Shape ThickenStayingFaces(const TopoDS_Shape& body, const ShapeMap& open, double thickness) {
    TopoDS_Shell stays;
    BRep_Builder shells;
    shells.MakeShell(stays);
    for (TopExp_Explorer face(body, TopAbs_FACE); face.More(); face.Next()) {
        if (!open.Contains(face.Current())) {
            shells.Add(stays, face.Current());
        }
    }
    if (!RunsSmoothly(stays)) {
        return {};
    }
    const auto thick = KernelAdapter::ThickenSurface(WrapShape(stays), thickness);
    return thick ? UnwrapShape(thick.value) : TopoDS_Shape();
}

std::optional<Result<Shape>> HollowPrism(const TopoDS_Shape& body, const ShapeMap& open, double thickness, TopologyHistory* history,
                                         TimeLimit& limit) {
    if (thickness > 0.0) {
        return std::nullopt;
    }
    TopologyTracker tracker(body, history);
    const TopoDS_Shape walls = PrismWalls(body, open, -thickness, tracker, limit);
    if (!IsHollow(body, open, walls, thickness)) {
        return std::nullopt;
    }
    return CountSolids(walls) > 1 ? Result<Shape>::Failure(kLoose) : tracker.Finish(Result<Shape>::Success(WrapShape(walls)));
}

} // namespace

std::optional<Result<Shape>> HollowAroundThread(const TopoDS_Shape& body, const ShapeMap& open, double thickness, TopologyHistory* history,
                                                TimeLimit& limit) {
    if (thickness > 0.0) {
        return std::nullopt;
    }
    // A groove does not change these two.
    const char* refused = nullptr;
    const auto plainWalls = [&](const TopoDS_Shape& plain, const ShapeMap& openings) {
        auto made = openings.IsEmpty() ? HollowWithoutOpening(plain, thickness, nullptr) : Result<Shape>();
        if (!made) {
            made = HollowThrough(plain, openings, thickness, nullptr, limit);
        }
        refused = made.error == kLoose ? kLoose : made.error == kNoRoomInside ? kNoRoomInside
                                                                              : nullptr;
        return made ? UnwrapShape(made.value) : TopoDS_Shape();
    };
    TopologyTracker tracker(body, history);
    const TopoDS_Shape walls = ThreadedWalls(body, open, -thickness, plainWalls, tracker, limit);
    if (refused != nullptr) {
        return Result<Shape>::Failure(refused);
    }
    constexpr double kBesideTheEnd = 0.02; // Where a groove runs out into a flat end, the walls get a little thicker.
    if (!IsHollow(body, open, walls, thickness, kBesideTheEnd)) {
        return std::nullopt;
    }
    return CountSolids(walls) > 1 ? Result<Shape>::Failure(kLoose) : tracker.Finish(Result<Shape>::Success(WrapShape(walls)));
}

Result<Shape> HollowThrough(const TopoDS_Shape& body, const ShapeMap& open, double thickness, TopologyHistory* history, TimeLimit& limit) {
    ShapeList openFaces;
    for (int i = 1; i <= open.Extent(); ++i) {
        openFaces.Append(open(i));
    }
    const TopologyTracker tracker(body, history);
    // Each of these fails for bodies that another one can do. The last two take long on bodies with many faces.
    static constexpr std::array kWays{
        Joining{GeomAbs_Arc, false}, Joining{GeomAbs_Intersection, false}, Joining{GeomAbs_Arc, true}, Joining{GeomAbs_Intersection, true}};
    const bool isLarge = HasFaces(body, 150);
    // Takes the library long. Older documents know the faces by the order that the library gives them.
    const bool isPrismFirst = isLarge && !LibraryFaceOrder::IsOn();
    if (isPrismFirst) {
        if (const auto made = HollowPrism(body, open, thickness, history, limit)) {
            return *made;
        }
    }
    for (const Joining& how : kWays) {
        if ((how.cutsAll && isLarge) || limit.IsOver()) {
            break;
        }
        const TopoDS_Shape walls = RunLibrary(body, openFaces, thickness, how, limit);
        if (IsHollow(body, open, walls, thickness)) {
            return tracker.Finish(Result<Shape>::Success(WrapShape(walls)));
        }
        // The other ways can work for minutes on walls without room, and do not stop when told to.
        if (&how == kWays.data() && thickness < 0.0 && ShareWithRoom(body, open, thickness) <= 0.0) {
            return Result<Shape>::Failure(kNoRoomInside);
        }
        if (&how == kWays.data() && !open.IsEmpty()) {
            if (auto made = HollowAroundThread(body, open, thickness, history, limit)) {
                return std::move(*made);
            }
        }
    }
    const TopoDS_Shape thick = ThickenStayingFaces(body, open, thickness);
    if (IsHollow(body, open, thick, thickness)) {
        return tracker.Finish(Result<Shape>::Success(WrapShape(thick)));
    }
    if (thickness < 0.0 && !limit.IsOver()) {
        TopologyTracker extended(body, history);
        const TopoDS_Shape walls = ExtendedWalls(body, open, -thickness, extended);
        if (IsHollow(body, open, walls, thickness)) {
            return CountSolids(walls) > 1 ? Result<Shape>::Failure(kLoose) : extended.Finish(Result<Shape>::Success(WrapShape(walls)));
        }
    }
    for (const CutOrder order : {CutOrder::AllAtOnce, CutOrder::OneByOne}) {
        if (thickness > 0.0 || limit.IsOver()) {
            break;
        }
        TopologyTracker layered(body, history);
        const TopoDS_Shape walls = LayeredWalls(body, open, -thickness, order, layered, limit);
        if (IsHollow(body, open, walls, thickness)) {
            return CountSolids(walls) > 1 ? Result<Shape>::Failure(kLoose) : layered.Finish(Result<Shape>::Success(WrapShape(walls)));
        }
    }
    // Leaves sharp corners inside where the layers give round ones, so it comes last.
    if (!isPrismFirst && !limit.IsOver()) {
        if (const auto made = HollowPrism(body, open, thickness, history, limit)) {
            return *made;
        }
    }
    return Result<Shape>::Failure(limit.IsOver() ? kTooLong : kNoWalls);
}

} // namespace spark3d::kernel::detail
