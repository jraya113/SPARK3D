#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/library_faults.hpp"

#include "edge_checks.hpp"
#include "kernel_helpers.hpp"
#include "time_limit.hpp"
#include "topology_tracker.hpp"

#include <BRepAdaptor_Surface.hxx>
#include <BRepBuilderAPI_MakeShape.hxx>
#include <BRepFilletAPI_MakeChamfer.hxx>
#include <BRepFilletAPI_MakeFillet.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRep_Tool.hxx>
#include <NCollection_IndexedDataMap.hxx>
#include <Standard_Failure.hxx>
#include <TopAbs_Orientation.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shape.hxx>
#include <gp_Ax2.hxx>
#include <gp_Dir.hxx>
#include <gp_Pnt.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::kernel {

using namespace detail;

namespace {

/// A radius at a place between 0, where the edge starts, and 1.
struct RadiusAt {
    double place = 0.0;
    double radius = 0.0;
};

/// The radii that make a rounded edge `chord` wide. More than one where the angle of the faces changes.
/// Empty for an edge without an angle.
std::vector<RadiusAt> RadiiForChord(const TopoDS_Shape& solid, const TopoDS_Edge& edge, double chord) {
    NCollection_IndexedDataMap<TopoDS_Shape, ShapeList, TopTools_ShapeMapHasher> neighbours;
    TopExp::MapShapesAndAncestors(solid, TopAbs_EDGE, TopAbs_FACE, neighbours);
    const ShapeList* faces = neighbours.Seek(edge);
    if (faces == nullptr || faces->Extent() != 2) {
        return {};
    }
    double first = 0.0;
    double last = 0.0;
    BRep_Tool::Range(edge, first, last);
    std::vector<RadiusAt> radii;
    constexpr int kPieces = 12;
    for (int i = 0; i <= kPieces; ++i) {
        const double at = first + (last - first) * i / kPieces;
        std::array<gp_Vec, 2> normals;
        std::size_t next = 0;
        for (const TopoDS_Shape& shape : *faces) {
            const TopoDS_Face face = TopoDS::Face(shape);
            double from = 0.0;
            double to = 0.0;
            const auto line = BRep_Tool::CurveOnSurface(edge, face, from, to);
            if (line.IsNull()) {
                return {};
            }
            const gp_Pnt2d place = line->Value(at);
            gp_Pnt point;
            gp_Vec u;
            gp_Vec v;
            BRepAdaptor_Surface(face).D1(place.X(), place.Y(), point, u, v);
            gp_Vec normal = u.Crossed(v);
            if (normal.Magnitude() < 1.0e-12) {
                return {};
            }
            normals[next++] = face.Orientation() == TopAbs_REVERSED ? normal.Reversed() : normal;
        }
        const double turn = normals[0].Angle(normals[1]);
        if (turn < 0.01) {
            return {};
        }
        radii.push_back({static_cast<double>(i) / kPieces, 0.5 * chord / std::sin(0.5 * turn)});
    }
    const auto [least, most] = std::minmax_element(radii.begin(), radii.end(),
                                                   [](const auto& a, const auto& b) { return a.radius < b.radius; });
    if (most->radius - least->radius < 1.0e-6 * most->radius) {
        return {radii.front()};
    }
    return radii;
}

/// Builds a fillet or a chamfer. False when Open CASCADE cannot do it, in whatever way it says so.
bool CanBuild(BRepBuilderAPI_MakeShape& maker) {
    try {
        const Handle(TimeLimit) limit = new TimeLimit(std::chrono::seconds(30));
        GuardLibrary([&] { maker.Build(limit->Range()); });
    } catch (const Standard_Failure&) {
        return false;
    }
    return maker.IsDone();
}

void AddRadii(BRepFilletAPI_MakeFillet& fillet, const TopoDS_Edge& edge, const std::vector<RadiusAt>& radii) {
    if (radii.size() == 1) {
        fillet.Add(radii.front().radius, edge);
        return;
    }
    NCollection_Array1<gp_Pnt2d> law(1, static_cast<int>(radii.size()));
    for (std::size_t i = 0; i < radii.size(); ++i) {
        law.SetValue(static_cast<int>(i) + 1, gp_Pnt2d(radii[i].place, radii[i].radius));
    }
    fillet.Add(law, edge);
}

Result<Shape> FilletOnce(const Shape& solid, const FilletSpec& spec, TopologyHistory* history) {
    const std::vector<int>& edgeIndices = spec.edgeIndices;
    const double radius = spec.radius;
    const char* const kNoRoom = "These edges cannot be rounded with this radius. A face beside them may be too narrow for it. Try a smaller one";
    if (solid.IsNull()) {
        return Result<Shape>::Failure("FilletEdges: input solid is null");
    }
    if (radius <= kEps || spec.endRadius < 0.0 || spec.middleRadius < 0.0) {
        return Result<Shape>::Failure("FilletEdges: radius must be strictly positive");
    }
    if (edgeIndices.empty()) {
        return Result<Shape>::Failure("FilletEdges: no edges specified");
    }
    try {
        ShapeMap edgeMap;
        TopExp::MapShapes(UnwrapShape(solid), TopAbs_EDGE, edgeMap);

        BRepFilletAPI_MakeFillet fillet(UnwrapShape(solid));
        for (std::size_t i = 0; i < edgeIndices.size(); ++i) {
            const int idx = edgeIndices[i];
            if (idx < 0 || idx >= edgeMap.Extent()) {
                return Result<Shape>::Failure(
                    "FilletEdges: edge index out of range (" + std::to_string(idx) + ")");
            }
            const TopoDS_Edge edge = TopoDS::Edge(edgeMap.FindKey(idx + 1));
            if (i < spec.ownRadii.size() && spec.ownRadii[i] > kEps) {
                fillet.Add(spec.ownRadii[i], edge);
            } else if (spec.isChord) {
                const auto radii = RadiiForChord(UnwrapShape(solid), edge, radius);
                if (radii.empty()) {
                    return Result<Shape>::Failure("Select edges where two faces meet at an angle");
                }
                AddRadii(fillet, edge, radii);
            } else if (spec.middleRadius > kEps) {
                if (spec.middleAt < 0.01 || spec.middleAt > 0.99) {
                    return Result<Shape>::Failure("The place of the middle radius must lie between the ends of the edge");
                }
                const double end = spec.endRadius > kEps ? spec.endRadius : radius;
                const double first = spec.flipped ? end : radius;
                const double last = spec.flipped ? radius : end;
                AddRadii(fillet, edge, {{0.0, first}, {spec.flipped ? 1.0 - spec.middleAt : spec.middleAt, spec.middleRadius}, {1.0, last}});
            } else if (spec.endRadius <= kEps) {
                fillet.Add(radius, edge);
            } else if (spec.flipped) {
                fillet.Add(spec.endRadius, radius, edge);
            } else {
                fillet.Add(radius, spec.endRadius, edge);
            }
        }
        if (!CanBuild(fillet)) {
            return Result<Shape>::Failure(kNoRoom);
        }
        // The widest radius there is
        double widest = std::max({radius, spec.endRadius, spec.middleRadius});
        for (const double own : spec.ownRadii) {
            widest = std::max(widest, own);
        }
        const auto section = [&](double turn) {
            return RoundCrossSection(turn, spec.isChord && turn > 0.01 ? 0.5 * widest / std::sin(0.5 * turn) : widest);
        };
        if (!ChangesOnlyEdges(UnwrapShape(solid), fillet, fillet.Shape(), widest, section)) {
            return Result<Shape>::Failure(kNoRoom);
        }
        TopologyTracker tracker(UnwrapShape(solid), history);
        ShapeList arguments;
        arguments.Append(UnwrapShape(solid));
        tracker.Apply(arguments, fillet);
        const auto rounded = CheckResult("FilletEdges", fillet.Shape());
        return rounded ? tracker.Finish(rounded) : Result<Shape>::Failure(kNoRoom);
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("FilletEdges", ex));
    }
}

} // namespace

Result<Shape> KernelAdapter::FilletEdges(
    const Shape& solid,
    const std::vector<int>& edgeIndices,
    double radius,
    TopologyHistory* history) {
    return FilletEdges(solid, FilletSpec{edgeIndices, radius}, history);
}

Result<Shape> KernelAdapter::ChamferEdges(
    const Shape& solid,
    const std::vector<int>& edgeIndices,
    double distance,
    TopologyHistory* history) {
    return ChamferEdges(solid, ChamferSpec{edgeIndices, distance}, history);
}

Result<Shape> KernelAdapter::FilletEdges(
    const Shape& solid,
    const FilletSpec& spec,
    TopologyHistory* history) {
    auto made = FilletOnce(solid, spec, history);
    // Merged edges can start and end elsewhere, so a radius that changes along them stays as it is.
    if (made || !spec.ownRadii.empty() || spec.endRadius > kEps || spec.middleRadius > kEps || spec.radius <= kEps) {
        return made;
    }
    auto again = OnMergedFaces(solid, spec.edgeIndices, history, [&](const Shape& body, const std::vector<int>& edges, TopologyHistory* step) {
        FilletSpec same = spec;
        same.edgeIndices = edges;
        return FilletOnce(body, same, step);
    });
    return again && *again ? std::move(*again) : made;
}

namespace {

constexpr const char* kNoRoomForChamfer =
    "These edges cannot be chamfered with this distance. A face beside them may be too narrow for it. Try a smaller one";

/// A chamfer on a piece of one straight edge. What the chamfer of the whole edge takes away is cut off
/// square at the ends of the piece.
Result<Shape> ChamferPart(const Shape& solid, const ChamferSpec& spec, TopologyHistory* history) {
    using Out = Result<Shape>;
    const auto all = KernelAdapter::EnumerateEdges(solid);
    if (spec.edgeIndices.size() != 1 || spec.edgeIndices[0] < 0 || spec.edgeIndices[0] >= static_cast<int>(all.size()) ||
        all[static_cast<std::size_t>(spec.edgeIndices[0])].curveType != EdgeCurveType::Line) {
        return Out::Failure("A chamfer on a part of an edge needs one straight edge");
    }
    const EdgeInfo& edge = all[static_cast<std::size_t>(spec.edgeIndices[0])];
    if (spec.partStart < 0.0 || spec.partStart + spec.partLength > edge.length + 1.0e-6) {
        return Out::Failure("The edge is shorter than that");
    }
    ChamferSpec whole;
    whole.edgeIndices.push_back(spec.edgeIndices[0]);
    whole.distance = spec.distance;
    whole.secondDistance = spec.secondDistance;
    whole.angleDegrees = spec.angleDegrees;
    whole.flipped = spec.flipped;
    const auto full = KernelAdapter::ChamferEdges(solid, whole);
    // In a corner that goes inwards, a chamfer adds material.
    const bool adds = full && VolumeOf(UnwrapShape(full.value)) > VolumeOf(UnwrapShape(solid));
    const auto taken = !full  ? full
                       : adds ? KernelAdapter::Boolean(full.value, solid, BooleanOp::Cut)
                              : KernelAdapter::Boolean(solid, full.value, BooleanOp::Cut);
    if (!taken) {
        return taken;
    }
    try {
        const Vec3& from = spec.partFromEnd ? edge.end : edge.start;
        const Vec3& to = spec.partFromEnd ? edge.start : edge.end;
        const gp_Dir along(to.x - from.x, to.y - from.y, to.z - from.z);
        const gp_Pnt start = gp_Pnt(from.x, from.y, from.z).Translated(gp_Vec(along) * spec.partStart);
        const double reach = 100.0 * (spec.distance + spec.secondDistance) + edge.length;
        const Shape piece = WrapShape(BRepPrimAPI_MakeCylinder(gp_Ax2(start, along), reach, spec.partLength).Shape());
        const auto cutter = KernelAdapter::Boolean(taken.value, piece, BooleanOp::Common);
        return cutter ? KernelAdapter::Boolean(solid, cutter.value, adds ? BooleanOp::Fuse : BooleanOp::Cut, history) : cutter;
    } catch (const Standard_Failure& ex) {
        return Out::Failure(FormatFailure("ChamferEdges", ex));
    }
}

Result<Shape> ChamferOnce(const Shape& solid, const ChamferSpec& spec, TopologyHistory* history) {
    const std::vector<int>& edgeIndices = spec.edgeIndices;
    const double distance = spec.distance;
    if (solid.IsNull()) {
        return Result<Shape>::Failure("ChamferEdges: input solid is null");
    }
    if (spec.secondDistance < 0.0 || spec.angleDegrees < 0.0 || spec.angleDegrees >= 90.0) {
        return Result<Shape>::Failure("The chamfer angle must be less than 90 degrees, and no size negative");
    }
    if (distance <= kEps) {
        return Result<Shape>::Failure("ChamferEdges: distance must be strictly positive");
    }
    if (edgeIndices.empty()) {
        return Result<Shape>::Failure("ChamferEdges: no edges specified");
    }
    try {
        ShapeMap edgeMap;
        TopExp::MapShapes(UnwrapShape(solid), TopAbs_EDGE, edgeMap);

        NCollection_IndexedDataMap<TopoDS_Shape, ShapeList, TopTools_ShapeMapHasher> neighbours;
        TopExp::MapShapesAndAncestors(UnwrapShape(solid), TopAbs_EDGE, TopAbs_FACE, neighbours);
        BRepFilletAPI_MakeChamfer chamfer(UnwrapShape(solid));
        for (int idx : edgeIndices) {
            if (idx < 0 || idx >= edgeMap.Extent()) {
                return Result<Shape>::Failure(
                    "ChamferEdges: edge index out of range (" + std::to_string(idx) + ")");
            }
            const TopoDS_Edge edge = TopoDS::Edge(edgeMap.FindKey(idx + 1));
            if (spec.secondDistance <= kEps && spec.angleDegrees <= kEps) {
                chamfer.Add(distance, edge);
                continue;
            }
            const ShapeList& faces = neighbours.FindFromKey(edge);
            const TopoDS_Face face = TopoDS::Face(spec.flipped ? faces.Last() : faces.First());
            if (spec.angleDegrees > kEps) {
                chamfer.AddDA(distance, spec.angleDegrees * std::numbers::pi / 180.0, edge, face);
            } else {
                chamfer.Add(distance, spec.secondDistance, edge, face);
            }
        }
        if (!CanBuild(chamfer)) {
            return Result<Shape>::Failure(kNoRoomForChamfer);
        }
        const auto section = [&](double turn) {
            const double angle = spec.angleDegrees * std::numbers::pi / 180.0;
            const double across = spec.angleDegrees > kEps ? distance * std::sin(angle) / std::sin(turn - angle)
                                                           : std::max(distance, spec.secondDistance);
            return across > 0.0 ? 0.5 * distance * across * std::sin(turn) : -1.0;
        };
        if (!ChangesOnlyEdges(UnwrapShape(solid), chamfer, chamfer.Shape(), std::max(distance, spec.secondDistance), section)) {
            return Result<Shape>::Failure(kNoRoomForChamfer);
        }
        TopologyTracker tracker(UnwrapShape(solid), history);
        ShapeList arguments;
        arguments.Append(UnwrapShape(solid));
        tracker.Apply(arguments, chamfer);
        return tracker.Finish(CheckResult("ChamferEdges", chamfer.Shape()));
    } catch (const Standard_Failure& ex) {
        return Result<Shape>::Failure(FormatFailure("ChamferEdges", ex));
    }
}

} // namespace

Result<Shape> KernelAdapter::ChamferEdges(
    const Shape& solid,
    const ChamferSpec& spec,
    TopologyHistory* history) {
    if (!solid.IsNull() && spec.partLength > 0.0) {
        return ChamferPart(solid, spec, history);
    }
    auto made = ChamferOnce(solid, spec, history);
    // Two different sizes need the order of the two faces, which can change when faces are merged.
    if (made || spec.secondDistance > kEps || spec.angleDegrees > kEps || spec.distance <= kEps) {
        return made;
    }
    auto again = OnMergedFaces(solid, spec.edgeIndices, history, [&](const Shape& body, const std::vector<int>& edges, TopologyHistory* step) {
        ChamferSpec same = spec;
        same.edgeIndices = edges;
        return ChamferOnce(body, same, step);
    });
    return again && *again ? std::move(*again) : made;
}

} // namespace spark3d::kernel
