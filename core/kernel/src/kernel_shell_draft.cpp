#include "spark3d/kernel/face_order.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/library_faults.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include "kernel_helpers.hpp"
#include "spark3d/kernel/mass_properties.hpp"
#include "open_shells.hpp"
#include "shell_bodies.hpp"
#include "side_work.hpp"
#include "steady_order.hpp"
#include "topology_tracker.hpp"
#include "wall_check.hpp"

#include <BRepAdaptor_Surface.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepAlgoAPI_Splitter.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <BRepOffsetAPI_DraftAngle.hxx>
#include <BRepOffsetAPI_MakeThickSolid.hxx>
#include <BRepOffset_MakeOffset.hxx>
#include <BRepTools_History.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <NCollection_IndexedDataMap.hxx>
#include <Standard_Failure.hxx>
#include <TopAbs_Orientation.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shape.hxx>
#include <TopoDS_Shell.hxx>
#include <gp_Dir.hxx>
#include <gp_Pln.hxx>
#include <gp_Pnt.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

namespace spark3d::kernel {

using namespace detail;

namespace {

Result<Shape> Hollow(const Shape& solid, const std::vector<int>& openFaceIndices, double thickness, TopologyHistory* history,
                     TimeLimit& limit) {
    if (solid.IsNull()) {
        return Result<Shape>::Failure("HollowSolid: input solid is null");
    }
    if (std::abs(thickness) <= kEps) {
        return Result<Shape>::Failure("HollowSolid: thickness must be non-zero");
    }
    try {
        ShapeMap faceMap;
        TopExp::MapShapes(UnwrapShape(solid), TopAbs_FACE, faceMap);

        ShapeMap open;
        for (int idx : openFaceIndices) {
            if (idx < 0 || idx >= faceMap.Extent()) {
                return Result<Shape>::Failure("HollowSolid: face index out of range");
            }
            open.Add(faceMap.FindKey(idx + 1));
        }
        if (open.IsEmpty() && thickness < 0.0 && HasFaces(UnwrapShape(solid), 150)) {
            return HollowThrough(UnwrapShape(solid), open, thickness, history, limit); // The other way takes long
        }
        if (open.IsEmpty()) {
            if (auto around = HollowAroundThread(UnwrapShape(solid), open, thickness, history, limit)) {
                return std::move(*around);
            }
            auto all = HollowWithoutOpening(UnwrapShape(solid), thickness, history);
            if (!all && thickness < 0.0) {
                auto layered = HollowThrough(UnwrapShape(solid), open, thickness, history, limit);
                return layered ? layered : all;
            }
            return all;
        }
        if (open.Extent() == faceMap.Extent()) {
            return Result<Shape>::Failure("Every face is open, so no wall is left. Leave at least one face closed");
        }

        return HollowThrough(UnwrapShape(solid), open, thickness, history, limit);
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("HollowSolid", ex));
    }
}

/// Runs a Shell that was refused again on the body with its divided faces merged. `spec` lists the
/// faces, and `make` does the work. Nothing when there was nothing to merge.
template <typename Make>
std::optional<Result<Shape>> OnMergedFaces(const Shape& solid, HollowSpec spec, TopologyHistory* history, Make make) {
    if (solid.IsNull()) {
        return std::nullopt;
    }
    try {
        std::vector<int> groups(static_cast<std::size_t>(SubShapeCount(UnwrapShape(solid), TopAbs_FACE)), 0);
        for (const auto& [faces, group] : {std::pair(&spec.openFaces, 1), std::pair(&spec.otherFaces, 2)}) {
            for (const int face : *faces) {
                if (face < 0 || static_cast<std::size_t>(face) >= groups.size()) {
                    return std::nullopt;
                }
                groups[static_cast<std::size_t>(face)] = group;
            }
        }
        const auto merged = MergeFaces(solid, groups);
        if (!merged) {
            return std::nullopt;
        }
        spec.openFaces = FacesAfter(*merged, spec.openFaces);
        spec.otherFaces = FacesAfter(*merged, spec.otherFaces);
        TopologyHistory step;
        auto made = make(merged->shape, spec, history != nullptr ? &step : nullptr);
        if (made && history != nullptr) {
            *history = JoinHistories(merged->history, step);
        }
        return made;
    } catch (const Standard_Failure&) {
        return std::nullopt;
    }
}

/// The faces, and those next to them on the same plane. The library gives a flat side in pieces one wall.
ShapeMap WholeSides(const TopoDS_Shape& body, const ShapeMap& faces) {
    NCollection_IndexedDataMap<TopoDS_Shape, ShapeList, TopTools_ShapeMapHasher> neighbours;
    TopExp::MapShapesAndAncestors(body, TopAbs_EDGE, TopAbs_FACE, neighbours);
    ShapeMap out = faces;
    for (int i = 1; i <= out.Extent(); ++i) { // Grows on the way
        const BRepAdaptor_Surface surface(TopoDS::Face(out.FindKey(i)));
        if (surface.GetType() != GeomAbs_Plane) {
            continue;
        }
        for (TopExp_Explorer edge(out.FindKey(i), TopAbs_EDGE); edge.More(); edge.Next()) {
            for (const TopoDS_Shape& next : neighbours.FindFromKey(edge.Current())) {
                const BRepAdaptor_Surface other(TopoDS::Face(next));
                if (other.GetType() == GeomAbs_Plane && other.Plane().Axis().IsParallel(surface.Plane().Axis(), 1.0e-6) &&
                    surface.Plane().Distance(other.Plane().Location()) < 1.0e-5) {
                    out.Add(next);
                }
            }
        }
    }
    return out;
}

/// Walls of one thickness, and of another one at the other faces of `spec`.
Result<Shape> HollowTwoWalls(const Shape& solid, const HollowSpec& spec, double thickness, TopologyHistory* history) {
    try {
        const TopoDS_Shape& body = UnwrapShape(solid);
        ShapeMap faces;
        TopExp::MapShapes(body, TopAbs_FACE, faces);
        BRepOffset_MakeOffset builder;
        builder.Initialize(body, thickness, 1.0e-4, BRepOffset_Skin, false, false, GeomAbs_Arc, true);
        ShapeMap open;
        ShapeMap others;
        const double otherThickness = thickness < 0.0 ? -spec.otherThickness : spec.otherThickness;
        for (const int index : spec.openFaces) {
            if (index < 0 || index >= faces.Extent()) {
                return Result<Shape>::Failure("HollowSolid: face index out of range");
            }
            open.Add(faces.FindKey(index + 1));
            builder.AddFace(TopoDS::Face(faces.FindKey(index + 1)));
        }
        for (const int index : spec.otherFaces) {
            if (index < 0 || index >= faces.Extent()) {
                return Result<Shape>::Failure("HollowSolid: face index out of range");
            }
            if (std::find(spec.openFaces.begin(), spec.openFaces.end(), index) != spec.openFaces.end()) {
                return Result<Shape>::Failure("An open face has no wall. Take it out of one of the two lists");
            }
            others.Add(faces.FindKey(index + 1));
            builder.SetOffsetOnFace(TopoDS::Face(faces.FindKey(index + 1)), otherThickness);
        }
        try {
            GuardLibrary([&builder] { builder.MakeThickSolid(); });
        } catch (const Standard_Failure&) {
            return Result<Shape>::Failure(kNoWalls);
        }
        if (!builder.IsDone()) {
            return Result<Shape>::Failure("Walls of different thickness do not work at these faces. Choose whole flat sides");
        }
        TopologyTracker tracker(body, history);
        const double before = VolumeOf(body);
        const TopoDS_Shape walls = OffsetInSteadyOrder(body, builder);
        if (std::abs(VolumeOf(walls) - before) <= 1.0e-9 * before) {
            return Result<Shape>::Failure("Walls of different thickness do not work at these faces. Choose whole flat sides");
        }
        auto checked = CheckResult("HollowSolid", walls);
        const auto areRight = [&](const ShapeMap& chosen) { return WallsAreRight(body, open, chosen, walls, thickness, otherThickness); };
        if (checked && !areRight(others) && !areRight(WholeSides(body, others))) {
            return Result<Shape>::Failure(kNoWalls);
        }
        return tracker.Finish(std::move(checked));
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("HollowSolid", ex));
    }
}

/// The faces with these indices. Those that the body does not have are left out.
ShapeMap FacesAt(const Shape& body, const std::vector<int>& indices) {
    ShapeMap faces;
    TopExp::MapShapes(UnwrapShape(body), TopAbs_FACE, faces);
    ShapeMap out;
    for (const int index : indices) {
        if (index >= 0 && index < faces.Extent()) {
            out.Add(faces.FindKey(index + 1));
        }
    }
    return out;
}

Result<Shape> HollowEvenly(const Shape& solid, const std::vector<int>& openFaceIndices, double thickness, TopologyHistory* history) {
    // Merged faces or thinner walls do not help then.
    const auto isKnown = [](const Result<Shape>& refused) { return refused.error == kNoRoomInside || refused.error == kLoose; };
    const auto hollow = [&](double wall, TopologyHistory* out, TimeLimit& limit) {
        auto walls = Hollow(solid, openFaceIndices, wall, out, limit);
        if (!walls && !isKnown(walls) && !limit.IsOver()) {
            HollowSpec spec;
            spec.openFaces = openFaceIndices;
            auto again = OnMergedFaces(solid, spec, out, [&](const Shape& body, const HollowSpec& faces, TopologyHistory* step) {
                return Hollow(body, faces.openFaces, wall, step, limit);
            });
            if (again && *again) {
                return std::move(*again);
            }
        }
        return walls;
    };
    const Handle(TimeLimit) limit = new TimeLimit(std::chrono::seconds(30));
    auto made = hollow(thickness, history, *limit);
    if (made || solid.IsNull() || thickness >= -kEps || isKnown(made)) {
        return made;
    }
    if (ShareWithRoom(UnwrapShape(solid), FacesAt(solid, openFaceIndices), thickness) < 0.5) {
        return Result<Shape>::Failure("The wall is too thick for most of this body, because walls from both sides would meet. Enter a thinner wall");
    }
    if (limit->IsOver()) {
        return made;
    }
    // When thin walls work at these faces, only the thickness is wrong.
    const auto box = KernelAdapter::ComputeBoundingBox(solid);
    const double thin = box ? 0.01 * std::min({box.value.SizeX(), box.value.SizeY(), box.value.SizeZ()}) : 0.0;
    const Handle(TimeLimit) shorter = new TimeLimit(std::chrono::seconds(5));
    if (thin > kEps && thin < -thickness && hollow(-thin, nullptr, *shorter)) {
        return Result<Shape>::Failure("The wall is too thick for a part of this body. A thinner wall works at these faces");
    }
    return made;
}

using MakeWalls = std::function<Result<Shape>(const Shape& solid, TopologyHistory* history)>;

/// Some steps of the library look at no time limit. This one gives up on them.
Result<Shape> WallsInTime(const Shape& solid, TopologyHistory* history, const MakeWalls& make) {
    if (solid.IsNull()) {
        return make(solid, history);
    }
    constexpr int kMostLeftBehind = 3; // More would keep the whole computer busy.
    constexpr std::chrono::seconds kLongest{50}; // Well over the other limits, for slow computers.
    struct Walls {
        Result<Shape> made;
        TopologyHistory history;
    };
    if (StepsLeftBehind() >= kMostLeftBehind) {
        return Result<Shape>::Failure(kTooLong);
    }
    const auto work = [make, isLibraryOrder = LibraryFaceOrder::IsOn(), body = WrapShape(WorkingCopy(UnwrapShape(solid)))]() {
        const LibraryFaceOrder order(isLibraryOrder); // Holds for one thread only.
        Walls out;
        out.made = make(body, &out.history);
        return out;
    };
    auto walls = ResultInTime<Walls>(work, kLongest);
    if (!walls) {
        return Result<Shape>::Failure(kTooLong);
    }
    if (walls->made && history) {
        *history = std::move(walls->history);
    }
    return std::move(walls->made);
}

} // namespace

Result<Shape> KernelAdapter::HollowSolid(const Shape& solid, const std::vector<int>& openFaceIndices, double thickness, TopologyHistory* history) {
    return WallsInTime(solid, history, [openFaceIndices, thickness](const Shape& body, TopologyHistory* made) {
        return HollowEvenly(body, openFaceIndices, thickness, made);
    });
}

Result<Shape> KernelAdapter::HollowSolid(const Shape& solid, const HollowSpec& spec, TopologyHistory* history) {
    if (spec.inside < 0.0 || spec.outside < 0.0 || spec.inside + spec.outside <= kEps) {
        return Result<Shape>::Failure("The walls need a thickness");
    }
    if (spec.inside > kEps && spec.outside > kEps) {
        if (!spec.otherFaces.empty()) {
            return Result<Shape>::Failure("Walls to both sides have the same thickness everywhere");
        }
        TopologyHistory first;
        TopologyHistory joined;
        const auto inner = HollowSolid(solid, spec.openFaces, -spec.inside, &first);
        const auto outer = inner ? HollowSolid(solid, spec.openFaces, spec.outside) : inner;
        const auto both = outer ? Boolean(inner.value, outer.value, BooleanOp::Fuse, &joined) : outer;
        if (both && history) {
            *history = JoinHistories(first, joined);
        }
        return both;
    }
    const double thickness = spec.inside > kEps ? -spec.inside : spec.outside;
    if (spec.otherFaces.empty()) {
        return HollowSolid(solid, spec.openFaces, thickness, history);
    }
    if (solid.IsNull() || spec.otherThickness <= kEps) {
        return Result<Shape>::Failure("The walls need a thickness");
    }
    return WallsInTime(solid, history, [spec, thickness](const Shape& whole, TopologyHistory* out) {
        auto made = HollowTwoWalls(whole, spec, thickness, out);
        if (!made) {
            auto again = OnMergedFaces(whole, spec, out, [&](const Shape& body, const HollowSpec& faces, TopologyHistory* step) {
                return HollowTwoWalls(body, faces, thickness, step);
            });
            if (again && *again) {
                return std::move(*again);
            }
        }
        return made;
    });
}

Result<Shape> KernelAdapter::MakeShell(
    const Shape& solid,
    const std::vector<int>& openFaceIndices,
    double thickness,
    TopologyHistory* history) {
    return HollowSolid(solid, openFaceIndices, thickness, history);
}

namespace {

/// Leans faces of `body`, which must be a working copy. Null when it does not work.
TopoDS_Shape LeanFaces(const TopoDS_Shape& body, const ShapeList& faces, const gp_Dir& pull, double degrees,
                       const gp_Pln& neutral, TopologyTracker& tracker) {
    BRepOffsetAPI_DraftAngle draft(body);
    bool isDone = true;
    try {
        // Some round and slanted faces make the library use a face that it did not find.
        GuardLibrary([&] {
            for (const TopoDS_Shape& face : faces) {
                draft.Add(TopoDS::Face(face), pull, degrees * 3.14159265358979323846 / 180.0, neutral, false);
                isDone = isDone && draft.AddDone();
                if (!isDone) {
                    return;
                }
            }
            draft.Build();
            isDone = draft.IsDone();
        });
    } catch (const Standard_Failure&) {
        return {};
    }
    if (!isDone) {
        return {};
    }
    // A draft replaces shapes one for one, but Modified() leaves out the drafted faces.
    BRepTools_History step;
    for (const TopAbs_ShapeEnum type : {TopAbs_FACE, TopAbs_EDGE}) {
        ShapeMap before;
        TopExp::MapShapes(body, type, before);
        for (int i = 1; i <= before.Extent(); ++i) {
            const TopoDS_Shape after = draft.ModifiedShape(before.FindKey(i));
            if (!after.IsNull() && !after.IsSame(before.FindKey(i))) {
                step.AddModified(before.FindKey(i), after);
            }
        }
    }
    tracker.Apply(step);
    return draft.Shape();
}

/// Divides the body at the plane, leans the faces of each part away from it, and joins the parts again.
Result<Shape> DraftBothSides(const TopoDS_Shape& body, const DraftSpec& spec, const gp_Dir& pull, const gp_Pln& plane,
                             TopologyHistory* history) {
    const char* failed = "The faces cannot lean this much";
    TopologyTracker tracker(body, history);
    const TopoDS_Shape working = WorkingCopy(body, &tracker);
    ShapeMap faces;
    TopExp::MapShapes(working, TopAbs_FACE, faces);
    Bnd_Box box;
    BRepBndLib::Add(working, box);
    const double size = 2.0 * (std::sqrt(box.SquareExtent()) + plane.Location().Distance(gp_Pnt(
        0.5 * (box.CornerMin().XYZ() + box.CornerMax().XYZ()))));
    ShapeList objects;
    objects.Append(working);
    ShapeList tools;
    tools.Append(BRepBuilderAPI_MakeFace(plane, -size, size, -size, size).Face());
    BRepAlgoAPI_Splitter splitter;
    splitter.SetArguments(objects);
    splitter.SetTools(tools);
    splitter.Build();
    if (!splitter.IsDone() || CountSolids(splitter.Shape()) < 2) {
        return Result<Shape>::Failure("The parting plane must pass through the body");
    }
    ShapeList chosen;
    for (const int index : spec.faceIndices) {
        if (index < 0 || index >= faces.Extent()) {
            return Result<Shape>::Failure("ApplyDraft: face index out of range");
        }
        const TopoDS_Shape& face = faces.FindKey(index + 1);
        const ShapeList& pieces = splitter.Modified(face);
        if (pieces.IsEmpty()) {
            chosen.Append(face);
        }
        for (const TopoDS_Shape& piece : pieces) {
            chosen.Append(piece);
        }
    }
    ShapeList arguments = objects;
    arguments.Append(tools.First());
    tracker.Apply(arguments, splitter);

    ShapeMap solids;
    TopExp::MapShapes(splitter.Shape(), TopAbs_SOLID, solids);
    ShapeList parts;
    for (int i = 1; i <= solids.Extent(); ++i) {
        const TopoDS_Shape& solid = solids.FindKey(i);
        ShapeMap own;
        TopExp::MapShapes(solid, TopAbs_FACE, own);
        ShapeList lean;
        for (const TopoDS_Shape& face : chosen) {
            if (own.Contains(face)) {
                lean.Append(own.FindKey(own.FindIndex(face)));
            }
        }
        if (lean.IsEmpty()) {
            parts.Append(solid);
            continue;
        }
        GProp_GProps mass;
        BRepGProp::VolumeProperties(solid, mass);
        const bool inFront = gp_Vec(plane.Location(), mass.CentreOfMass()).Dot(gp_Vec(pull)) > 0.0;
        const TopoDS_Shape leaned = LeanFaces(solid, lean, inFront ? pull : pull.Reversed(),
                                              inFront ? spec.angleDegrees : spec.angleBehindDegrees, plane, tracker);
        if (leaned.IsNull() || !BRepCheck_Analyzer(leaned).IsValid()) {
            return Result<Shape>::Failure(failed);
        }
        parts.Append(leaned);
    }
    ShapeList one;
    one.Append(parts.First());
    ShapeList others = parts;
    others.RemoveFirst();
    BRepAlgoAPI_Fuse fuse;
    fuse.SetArguments(one);
    fuse.SetTools(others);
    fuse.Build();
    if (!fuse.IsDone()) {
        return Result<Shape>::Failure(failed);
    }
    fuse.SimplifyResult(); // Faces that do not lean need no line at the plane.
    tracker.Apply(parts, fuse);
    if (CountSolids(fuse.Shape()) != CountSolids(body)) {
        return Result<Shape>::Failure(failed);
    }
    return tracker.Finish(CheckResult("ApplyDraft", fuse.Shape()));
}

} // namespace

Result<Shape> KernelAdapter::ApplyDraft(
    const Shape& solid,
    const DraftSpec& spec,
    TopologyHistory* history) {
    if (solid.IsNull() || spec.faceIndices.empty()) {
        return Result<Shape>::Failure("ApplyDraft: solid or face indices empty");
    }
    Vec3 pull{};
    Vec3 neutralN{};
    if (!NormalizeVec(spec.pullDirection, pull) || !NormalizeVec(spec.neutralPlane.normal, neutralN)) {
        return Result<Shape>::Failure("ApplyDraft: invalid pull direction or neutral plane");
    }
    try {
        const gp_Dir pullDir(pull.x, pull.y, pull.z);
        const gp_Pln neutralPln(ToPoint(spec.neutralPlane.origin), gp_Dir(neutralN.x, neutralN.y, neutralN.z));
        if (std::abs(spec.angleBehindDegrees) > kEps) {
            return DraftBothSides(UnwrapShape(solid), spec, pullDir, neutralPln, history);
        }
        TopologyTracker tracker(UnwrapShape(solid), history);
        const TopoDS_Shape working = WorkingCopy(UnwrapShape(solid), &tracker);
        ShapeMap faceMap;
        TopExp::MapShapes(working, TopAbs_FACE, faceMap);
        ShapeList faces;
        for (int idx : spec.faceIndices) {
            if (idx < 0 || idx >= faceMap.Extent()) {
                return Result<Shape>::Failure("ApplyDraft: face index out of range");
            }
            faces.Append(faceMap.FindKey(idx + 1));
        }
        const TopoDS_Shape leaned = LeanFaces(working, faces, pullDir, spec.angleDegrees, neutralPln, tracker);
        if (leaned.IsNull()) {
            return Result<Shape>::Failure("The faces cannot lean this much");
        }
        return tracker.Finish(CheckResult("ApplyDraft", leaned));
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("ApplyDraft", ex));
    }
}

} // namespace spark3d::kernel
