#include "mass_properties.hpp"

#include <BRepAdaptor_Surface.hxx>
#include <BRepBuilderAPI_NurbsConvert.hxx>
#include <BRepGProp.hxx>
#include <BRep_Builder.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>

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

} // namespace

GProp_GProps VolumeProperties(const TopoDS_Shape& shape) {
    GProp_GProps props;
    BRepGProp::VolumeProperties(Measurable(shape), props, kRelativeError);
    return props;
}

GProp_GProps SurfaceProperties(const TopoDS_Shape& shape) {
    GProp_GProps props;
    BRepGProp::SurfaceProperties(Measurable(shape), props, kRelativeError);
    return props;
}

} // namespace spark3d::kernel
