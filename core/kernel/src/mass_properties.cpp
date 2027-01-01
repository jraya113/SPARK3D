#include "mass_properties.hpp"

#include <BRepAdaptor_Surface.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepBuilderAPI_NurbsConvert.hxx>
#include <BRepGProp.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRep_Builder.hxx>
#include <Bnd_Box.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>

#include <algorithm>
#include <cmath>

namespace spark3d::kernel {

namespace {

constexpr double kRelativeError = 1.0e-6;

/// Open CASCADE measures extruded and revolved splines wrongly, but the same faces as plain splines
/// correctly.
bool NeedsConversion(const TopoDS_Shape& face) {
    const auto type = BRepAdaptor_Surface(TopoDS::Face(face), false).GetType();
    return type == GeomAbs_SurfaceOfExtrusion || type == GeomAbs_SurfaceOfRevolution;
}

TopoDS_Shape Measurable(const TopoDS_Shape& shape) {
    BRep_Builder builder;
    TopoDS_Compound faces;
    builder.MakeCompound(faces);
    bool changed = false;
    for (TopExp_Explorer each(shape, TopAbs_FACE); each.More(); each.Next()) {
        TopoDS_Shape face = each.Current();
        if (NeedsConversion(face)) {
            if (BRepBuilderAPI_NurbsConvert convert(face, true); convert.IsDone()) {
                face = convert.Shape();
                changed = true;
            }
        }
        builder.Add(faces, face);
    }
    return changed ? faces : shape;
}

/// To about half a percent, but without the surfaces, so that no fault in them matters.
double VolumeOfTriangles(const TopoDS_Shape& shape) {
    Bnd_Box box;
    BRepBndLib::Add(shape, box);
    const TopoDS_Shape copy = BRepBuilderAPI_Copy(shape).Shape(); // Keeps the triangles out of the document.
    const BRepMesh_IncrementalMesh mesh(copy, std::max(1.0e-6, 1.0e-3 * std::sqrt(box.SquareExtent())), false, 0.1);
    GProp_GProps props;
    BRepGProp::VolumeProperties(copy, props, false, false, true);
    return props.Mass();
}

} // namespace

GProp_GProps VolumeProperties(const TopoDS_Shape& shape) {
    GProp_GProps props;
    const TopoDS_Shape measurable = Measurable(shape);
    BRepGProp::VolumeProperties(measurable, props, kRelativeError);
    if (measurable.IsSame(shape)) {
        return props;
    }
    // Some revolved faces that touch their axis are the other way round: wrong as splines, and right as they are.
    GProp_GProps plain;
    BRepGProp::VolumeProperties(shape, plain, kRelativeError);
    if (std::abs(plain.Mass() - props.Mass()) <= 0.01 * std::abs(props.Mass())) {
        return props;
    }
    const double about = VolumeOfTriangles(shape);
    return std::abs(plain.Mass() - about) < std::abs(props.Mass() - about) ? plain : props;
}

GProp_GProps SurfaceProperties(const TopoDS_Shape& shape) {
    GProp_GProps props;
    BRepGProp::SurfaceProperties(Measurable(shape), props, kRelativeError);
    return props;
}

} // namespace spark3d::kernel
