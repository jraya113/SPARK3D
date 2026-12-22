#include "sheet_geometry.hpp"

#include <BOPTools_AlgoTools3D.hxx>
#include <BRepGProp.hxx>
#include <BRepIntCurveSurface_Inter.hxx>
#include <BRepTools.hxx>
#include <BRep_Tool.hxx>
#include <GProp_GProps.hxx>
#include <GeomAPI_ProjectPointOnSurf.hxx>
#include <GeomLProp_SLProps.hxx>
#include <Geom_Surface.hxx>
#include <IntTools_Context.hxx>
#include <TopAbs_Orientation.hxx>
#include <TopExp.hxx>
#include <TopoDS.hxx>
#include <gp_Lin.hxx>

#include <algorithm>
#include <cmath>
#include <limits>

namespace spark3d::sheetmetal {

namespace {

std::optional<gp_Dir> NormalAtParameters(const TopoDS_Face& face, double u, double v) {
    GeomLProp_SLProps properties(BRep_Tool::Surface(face), u, v, 1, 1.0e-9);
    if (!properties.IsNormalDefined()) {
        return std::nullopt;
    }
    gp_Dir normal = properties.Normal();
    if (face.Orientation() == TopAbs_REVERSED) {
        normal.Reverse();
    }
    return normal;
}

} // namespace

ShapeMap SubShapes(const TopoDS_Shape& shape, TopAbs_ShapeEnum type) {
    ShapeMap map;
    if (!shape.IsNull()) {
        TopExp::MapShapes(shape, type, map);
    }
    return map;
}

TopoDS_Solid OnlySolid(const TopoDS_Shape& shape) {
    const ShapeMap solids = SubShapes(shape, TopAbs_SOLID);
    return solids.Extent() == 1 ? TopoDS::Solid(solids(1)) : TopoDS_Solid();
}

std::optional<SurfacePoint> PointInside(const TopoDS_Face& face) {
    gp_Pnt point;
    gp_Pnt2d parameters;
    const Handle(IntTools_Context) context = new IntTools_Context;
    if (BOPTools_AlgoTools3D::PointInFace(face, point, parameters, context) != 0) {
        return std::nullopt;
    }
    const auto normal = NormalAtParameters(face, parameters.X(), parameters.Y());
    return normal ? std::optional(SurfacePoint{point, *normal}) : std::nullopt;
}

std::optional<gp_Dir> NormalAt(const TopoDS_Face& face, const gp_Pnt& point) {
    double u1 = 0.0;
    double u2 = 0.0;
    double v1 = 0.0;
    double v2 = 0.0;
    BRepTools::UVBounds(face, u1, u2, v1, v2);
    const GeomAPI_ProjectPointOnSurf projection(point, BRep_Tool::Surface(face), u1, u2, v1, v2);
    if (projection.NbPoints() == 0) {
        return std::nullopt;
    }
    double u = 0.0;
    double v = 0.0;
    projection.LowerDistanceParameters(u, v);
    return NormalAtParameters(face, u, v);
}

double MaterialDepth(const TopoDS_Shape& solid, const gp_Pnt& point, const gp_Dir& direction) {
    double nearest = std::numeric_limits<double>::max();
    BRepIntCurveSurface_Inter hits;
    for (hits.Init(solid, gp_Lin(point, direction), 1.0e-7); hits.More(); hits.Next()) {
        if (hits.W() > kLengthTolerance) {
            nearest = std::min(nearest, hits.W());
        }
    }
    return nearest == std::numeric_limits<double>::max() ? 0.0 : nearest;
}

double AreaOf(const TopoDS_Shape& shape) {
    GProp_GProps properties;
    BRepGProp::SurfaceProperties(shape, properties);
    return std::abs(properties.Mass());
}

double VolumeOf(const TopoDS_Shape& shape) {
    GProp_GProps properties;
    BRepGProp::VolumeProperties(shape, properties);
    return std::abs(properties.Mass());
}

} // namespace spark3d::sheetmetal
