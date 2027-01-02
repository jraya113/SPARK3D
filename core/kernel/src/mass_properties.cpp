#include "spark3d/kernel/mass_properties.hpp"

#include <BRepAdaptor_Surface.hxx>
#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepBuilderAPI_NurbsConvert.hxx>
#include <BRepGProp.hxx>
#include <BRepGProp_Domain.hxx>
#include <BRepGProp_Face.hxx>
#include <BRepGProp_Sinert.hxx>
#include <BRepGProp_Vinert.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <OSD_Parallel.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <gp.hxx>
#include <gp_Pnt.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

namespace spark3d::kernel {

namespace {

constexpr double kRelativeError = 1.0e-6;
constexpr double kMisread = 1.0e-5; // Measurements that differ by more can't both be right.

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

/// Whether one of the faces goes around more than once, such as the side of a thread or a spring.
bool HasWindingFace(const TopoDS_Shape& shape) {
    constexpr int kSteps = 500;
    for (TopExp_Explorer each(shape, TopAbs_FACE); each.More(); each.Next()) {
        const BRepAdaptor_Surface surface(TopoDS::Face(each.Current()));
        if (surface.GetType() < GeomAbs_BezierSurface) {
            continue;
        }
        const double u0 = surface.FirstUParameter();
        const double v0 = surface.FirstVParameter();
        const double u1 = surface.LastUParameter();
        const double v1 = surface.LastVParameter();
        for (const bool alongU : {true, false}) {
            double turned = 0.0;
            gp_Vec before;
            for (int i = 0; i <= kSteps; ++i) {
                const double t = static_cast<double>(i) / kSteps;
                gp_Pnt at;
                gp_Vec du;
                gp_Vec dv;
                surface.D1(alongU ? u0 + t * (u1 - u0) : 0.5 * (u0 + u1), alongU ? 0.5 * (v0 + v1) : v0 + t * (v1 - v0), at, du, dv);
                const gp_Vec& now = alongU ? du : dv;
                if (now.Magnitude() > gp::Resolution()) {
                    turned += before.Magnitude() > gp::Resolution() ? before.Angle(now) : 0.0;
                    before = now;
                }
            }
            if (turned > 2.5 * std::numbers::pi) {
                return true;
            }
        }
    }
    return false;
}

bool IsFreeForm(const TopoDS_Face& face) {
    return BRepAdaptor_Surface(face, false).GetType() >= GeomAbs_BezierSurface;
}

/// Measures the faces of at most one solid at the same time and adds them up in their order, so the result is the one that
/// BRepGProp gives, to the last digit. That takes seconds on free-form faces. False, without a result, on anything
/// that BRepGProp treats in another way, or where it is quick.
template <typename Inertia>
bool MeasureTogether(const TopoDS_Shape& shape, GProp_GProps& sum, double relativeError) {
    constexpr int kWorthIt = 4;
    std::vector<TopoDS_Face> faces;
    int freeForm = 0;
    for (TopExp_Explorer each(shape, TopAbs_FACE); each.More(); each.Next()) {
        const TopoDS_Face& face = TopoDS::Face(each.Current());
        TopLoc_Location place;
        const bool isOutside = face.Orientation() == TopAbs_FORWARD || face.Orientation() == TopAbs_REVERSED;
        if (!isOutside || face.NbChildren() == 0 || BRep_Tool::Surface(face, place).IsNull()) {
            return false;
        }
        freeForm += IsFreeForm(face) ? 1 : 0;
        faces.push_back(face);
    }
    int solids = 0;
    for (TopExp_Explorer each(shape, TopAbs_SOLID); each.More(); each.Next()) {
        ++solids;
    }
    if (solids > 1 || freeForm < kWorthIt) {
        return false;
    }
    gp_XYZ middle(0.0, 0.0, 0.0);
    int corners = 0;
    for (TopExp_Explorer each(shape, TopAbs_VERTEX); each.More(); each.Next(), ++corners) {
        middle += BRep_Tool::Pnt(TopoDS::Vertex(each.Current())).XYZ();
    }
    if (corners == 0) {
        return false;
    }
    middle /= corners;
    std::vector<GProp_GProps> parts(faces.size());
    OSD_Parallel::For(0, static_cast<int>(faces.size()), [&](int i) {
        const auto at = static_cast<std::size_t>(i);
        BRepGProp_Face surface;
        surface.Load(faces[at]);
        BRepGProp_Domain border;
        border.Init(faces[at]);
        Inertia inertia;
        inertia.SetLocation(gp_Pnt(middle));
        inertia.Perform(surface, border, relativeError);
        parts[at] = inertia;
    });
    sum = GProp_GProps(gp_Pnt(0.0, 0.0, 0.0).Transformed(shape.Location()));
    for (const auto& part : parts) {
        sum.Add(part);
    }
    return true;
}

/// With a tolerance, Open CASCADE now and then misreads long faces that wind around an axis, such as the sides of a
/// thread. Without one, it misreads others. A third way, which can take minutes on other faces, then decides.
GProp_GProps Measure(const TopoDS_Shape& shape, double relativeError) {
    GProp_GProps adaptive;
    if (!MeasureTogether<BRepGProp_Vinert>(shape, adaptive, relativeError)) {
        BRepGProp::VolumeProperties(shape, adaptive, relativeError);
    }
    GProp_GProps simple;
    BRepGProp::VolumeProperties(shape, simple);
    const double size = std::cbrt(std::abs(adaptive.Mass()));
    if (std::abs(simple.Mass() - adaptive.Mass()) <= kMisread * std::abs(adaptive.Mass()) &&
        simple.CentreOfMass().Distance(adaptive.CentreOfMass()) <= 10.0 * kMisread * size) {
        return adaptive;
    }
    GProp_GProps judge;
    if (!HasWindingFace(shape) || BRepGProp::VolumePropertiesGK(shape, judge, 1.0e-4, false, false, true) < 0.0) {
        return adaptive;
    }
    const auto off = [&](const GProp_GProps& each) {
        return std::abs(each.Mass() - judge.Mass()) / (size * size) + each.CentreOfMass().Distance(judge.CentreOfMass());
    };
    return off(simple) < off(adaptive) ? simple : adaptive;
}

} // namespace

GProp_GProps VolumeProperties(const TopoDS_Shape& shape, double relativeError) {
    const TopoDS_Shape measurable = Measurable(shape);
    const GProp_GProps props = Measure(measurable, relativeError);
    if (measurable.IsSame(shape)) {
        return props;
    }
    // Some revolved faces that touch their axis are the other way round: wrong as splines, and right as they are.
    const GProp_GProps plain = Measure(shape, relativeError);
    if (std::abs(plain.Mass() - props.Mass()) <= 0.01 * std::abs(props.Mass())) {
        return props;
    }
    const double about = VolumeOfTriangles(shape);
    return std::abs(plain.Mass() - about) < std::abs(props.Mass() - about) ? plain : props;
}

GProp_GProps SurfaceProperties(const TopoDS_Shape& shape) {
    return PlainSurfaceProperties(Measurable(shape), kRelativeError);
}

GProp_GProps PlainSurfaceProperties(const TopoDS_Shape& shape, double relativeError) {
    GProp_GProps props;
    if (!MeasureTogether<BRepGProp_Sinert>(shape, props, relativeError)) {
        BRepGProp::SurfaceProperties(shape, props, relativeError);
    }
    return props;
}

} // namespace spark3d::kernel
