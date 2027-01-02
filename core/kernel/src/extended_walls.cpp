#include "extended_walls.hpp"

#include "shell_bodies.hpp"
#include "spark3d/kernel/library_faults.hpp"

#include <BRepAdaptor_Surface.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepLib.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <GeomAbs_Shape.hxx>
#include <NCollection_IndexedDataMap.hxx>
#include <Standard_Failure.hxx>
#include <TopAbs_Orientation.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <gp_Pln.hxx>
#include <gp_Vec.hxx>

namespace spark3d::kernel::detail {

namespace {

using FacesOfEdges = NCollection_IndexedDataMap<TopoDS_Shape, ShapeList, TopTools_ShapeMapHasher>;

/// Out of the body
gp_Vec OutOf(const TopoDS_Face& flat) {
    const gp_Pln plane = BRepAdaptor_Surface(flat, false).Plane();
    const gp_Vec out = gp_Vec(plane.XAxis().Direction()).Crossed(gp_Vec(plane.YAxis().Direction()));
    return flat.Orientation() == TopAbs_REVERSED ? out.Reversed() : out;
}

/// Whether the face is flat, and runs smoothly into another one at each of its edges
bool IsFlatAndSmooth(const TopoDS_Face& face, const FacesOfEdges& neighbours) {
    constexpr double kSmooth = 0.02; // Radians, about one degree
    if (BRepAdaptor_Surface(face, false).GetType() != GeomAbs_Plane) {
        return false;
    }
    for (TopExp_Explorer edge(face, TopAbs_EDGE); edge.More(); edge.Next()) {
        const ShapeList& both = neighbours.FindFromKey(edge.Current());
        if (both.Extent() != 2 ||
            BRepLib::ContinuityOfFaces(TopoDS::Edge(edge.Current()), TopoDS::Face(both.First()), TopoDS::Face(both.Last()), kSmooth) == GeomAbs_C0) {
            return false;
        }
    }
    return true;
}

/// The face as a layer, `height` along its normal
TopoDS_Shape LayerOn(const TopoDS_Shape& face, double height) {
    return BRepPrimAPI_MakePrism(face, OutOf(TopoDS::Face(face)) * height, true).Shape();
}

/// The room between the walls. It goes out through the open faces.
TopoDS_Shape RoomIn(const TopoDS_Shape& body, const ShapeMap& open, double thickness) {
    constexpr double kLayer = 3.0; // Thicknesses, because the layer gets a wall too
    TopoDS_Shape whole = body;
    for (int i = 1; i <= open.Extent() && !whole.IsNull(); ++i) {
        whole = RunBoolean<BRepAlgoAPI_Fuse>(whole, LayerOn(open(i), kLayer * thickness), nullptr);
    }
    if (whole.IsNull() || CountSolids(whole) != 1) {
        return {};
    }
    TopoDS_Shape room = OffsetSolid(TopExp_Explorer(whole, TopAbs_SOLID).Current(), -thickness);
    // So far, a quarter round stays along the border. The walls shall end straight there.
    for (int i = 1; i <= open.Extent() && !room.IsNull(); ++i) {
        room = RunBoolean<BRepAlgoAPI_Fuse>(room, LayerOn(open(i), -thickness), nullptr);
    }
    return room;
}

} // namespace

TopoDS_Shape ExtendedWalls(const TopoDS_Shape& body, const ShapeMap& open, double thickness, TopologyTracker& tracker) {
    try {
        FacesOfEdges neighbours;
        TopExp::MapShapesAndAncestors(body, TopAbs_EDGE, TopAbs_FACE, neighbours);
        for (int i = 1; i <= open.Extent(); ++i) {
            if (!IsFlatAndSmooth(TopoDS::Face(open(i)), neighbours)) {
                return {};
            }
        }
        TopoDS_Shape walls;
        GuardLibrary([&] {
            const TopoDS_Shape room = open.IsEmpty() ? TopoDS_Shape() : RoomIn(body, open, thickness);
            if (!room.IsNull()) {
                walls = RunBoolean<BRepAlgoAPI_Cut>(body, room, &tracker);
            }
        });
        return walls.IsNull() || CountSolids(walls) != 1 ? walls : TopExp_Explorer(walls, TopAbs_SOLID).Current();
    } catch (const Standard_Failure&) {
        return {};
    }
}

} // namespace spark3d::kernel::detail
