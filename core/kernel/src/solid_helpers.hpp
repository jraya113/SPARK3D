#pragma once

// What the files for solids from sketches share. Private to core/kernel.

#include "occt_helpers.hpp"

#include <BRepAdaptor_CompCurve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepBuilderAPI_PipeError.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepLib.hxx>
#include <BRepTools_WireExplorer.hxx>
#include <NCollection_HSequence.hxx>
#include <ShapeAnalysis_FreeBounds.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Solid.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Lin.hxx>
#include <gp_Pln.hxx>

#include <optional>

namespace spark3d::kernel {

inline constexpr double kNear = 1.0e-5;

inline TopoDS_Shape CopyOf(const TopoDS_Shape& shape) {
    return BRepBuilderAPI_Copy(shape, false).Shape(); // Booleans write to the shapes they are given.
}

inline Result<Shape> Checked(const TopoDS_Shape& shape, const char* failure) {
    if (shape.IsNull() || SubShapes(shape, TopAbs_SOLID).IsEmpty() || !BRepCheck_Analyzer(shape, true).IsValid()) {
        return Result<Shape>::Failure(failure);
    }
    return Result<Shape>::Success(WrapShape(shape));
}

/// The plane that a set of profile faces lies in.
inline std::optional<gp_Pln> PlaneOf(const TopoDS_Shape& faces) {
    const ShapeMap all = SubShapes(faces, TopAbs_FACE);
    if (all.IsEmpty()) {
        return std::nullopt;
    }
    const BRepAdaptor_Surface surface(TopoDS::Face(all.FindKey(1)));
    if (surface.GetType() != GeomAbs_Plane) {
        return std::nullopt;
    }
    return surface.Plane();
}

inline Result<Shape> ChainOf(const Handle(NCollection_HSequence<TopoDS_Shape>)& edges) {
    if (edges->IsEmpty()) {
        return Result<Shape>::Failure("The path is empty");
    }
    const auto wires = ShapeAnalysis_FreeBounds::ConnectEdgesToWires(edges, 1.0e-4, false);
    if (wires->Length() != 1) {
        return Result<Shape>::Failure("The path must be one connected line without branches");
    }
    const TopoDS_Wire wire = TopoDS::Wire(wires->Value(1));
    int ordered = 0;
    for (BRepTools_WireExplorer it(wire); it.More(); it.Next()) {
        ++ordered;
    }
    if (ordered != edges->Length()) {
        return Result<Shape>::Failure("The path must be one connected line without branches");
    }
    return Result<Shape>::Success(WrapShape(wire));
}

inline const char* PipeError(BRepBuilderAPI_PipeError status) {
    return status == BRepBuilderAPI_PlaneNotIntersectGuide
               ? "The path does not pass the profile"
               : "The profile cannot follow this path. A bend may be too tight for its size";
}

inline void OrientSolid(TopoDS_Shape& shape) {
    if (shape.ShapeType() == TopAbs_SOLID) {
        TopoDS_Solid solid = TopoDS::Solid(shape);
        BRepLib::OrientClosedSolid(solid);
        shape = solid;
    }
}

/// Where a wire starts and ends, and which way it runs there.
struct WireEnds {
    gp_Pnt start;
    gp_Pnt end;
    gp_Vec startDirection;
    gp_Vec endDirection;
};
inline WireEnds EndsOf(const TopoDS_Wire& wire) {
    const BRepAdaptor_CompCurve curve(wire);
    WireEnds ends;
    curve.D1(curve.FirstParameter(), ends.start, ends.startDirection);
    curve.D1(curve.LastParameter(), ends.end, ends.endDirection);
    return ends;
}

inline bool IsStraight(const TopoDS_Wire& wire) {
    const WireEnds ends = EndsOf(wire);
    const gp_Lin line(ends.start, gp_Dir(gp_Vec(ends.start, ends.end)));
    const BRepAdaptor_CompCurve curve(wire);
    constexpr int kSamples = 64;
    for (int i = 1; i < kSamples; ++i) {
        const double at = curve.FirstParameter() +
                          (curve.LastParameter() - curve.FirstParameter()) * i / kSamples;
        if (line.Distance(curve.Value(at)) > kNear) {
            return false;
        }
    }
    return true;
}

/// The flat band between two lines beside an open wire that lies in `plane`. `left` and `right` are how
/// far they lie from it, seen with the normal pointing at you. Fails with `failure`.
Result<Shape> BandAlong(const TopoDS_Wire& line, const gp_Pln& plane, double left, double right, const char* failure);

} // namespace spark3d::kernel
