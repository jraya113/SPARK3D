#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/kernel/occt_shape.hpp"

#include "kernel_helpers.hpp"
#include "spark3d/kernel/mass_properties.hpp"
#include "placed_copy.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <BRepGProp_Face.hxx>
#include <BRepTools.hxx>
#include <BRepTopAdaptor_FClass2d.hxx>
#include <BRep_Tool.hxx>
#include <GCPnts_QuasiUniformDeflection.hxx>
#include <GProp_GProps.hxx>
#include <GeomAbs_SurfaceType.hxx>
#include <Message.hxx>
#include <Message_Messenger.hxx>
#include <Message_PrinterOStream.hxx>
#include <Standard_Failure.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shape.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Circ.hxx>
#include <gp_Dir.hxx>
#include <gp_Pln.hxx>
#include <gp_Pnt.hxx>
#include <gp_Vec.hxx>

#include <cmath>
#include <cstddef>
#include <mutex>
#include <optional>
#include <utility>
#include <vector>

namespace spark3d::kernel {

using namespace detail;

namespace {

Vec3 FromPnt(const gp_Pnt& p) {
    return Vec3{p.X(), p.Y(), p.Z()};
}

FaceSurfaceType ToSurfaceType(GeomAbs_SurfaceType type) {
    switch (type) {
    case GeomAbs_Plane:
        return FaceSurfaceType::Plane;
    case GeomAbs_Cylinder:
        return FaceSurfaceType::Cylinder;
    case GeomAbs_Cone:
        return FaceSurfaceType::Cone;
    case GeomAbs_Sphere:
        return FaceSurfaceType::Sphere;
    case GeomAbs_Torus:
        return FaceSurfaceType::Torus;
    case GeomAbs_BSplineSurface:
        return FaceSurfaceType::BSpline;
    case GeomAbs_BezierSurface:
        return FaceSurfaceType::Bezier;
    default:
        return FaceSurfaceType::Other;
    }
}

/// The center of a flat face as if it had no holes. Nothing for a face without holes.
std::optional<gp_Pnt> CenterInsideBorder(const TopoDS_Face& face, const gp_Pln& plane) {
    int wires = 0;
    for (TopExp_Explorer it(face, TopAbs_WIRE); it.More(); it.Next()) {
        ++wires;
    }
    const TopoDS_Wire border = wires > 1 ? BRepTools::OuterWire(face) : TopoDS_Wire();
    if (border.IsNull()) {
        return std::nullopt;
    }
    BRepBuilderAPI_MakeFace whole(plane, border);
    if (!whole.IsDone()) {
        return std::nullopt;
    }
    GProp_GProps props;
    BRepGProp::SurfaceProperties(whole.Face(), props);
    return std::abs(props.Mass()) > kEps ? std::optional(props.CentreOfMass()) : std::nullopt;
}

} // namespace

namespace {

/// A shape never changes, so that one check is enough, and moving it keeps it right.
bool IsValidShape(const Shape& shape) {
    if (const auto& origin = shape.Impl()->origin) {
        return IsValidShape(origin->original);
    }
    ShapeMeasures& measures = shape.Impl()->measures;
    {
        const std::scoped_lock lock(measures.busy);
        if (measures.isValid) {
            return *measures.isValid;
        }
    }
    const bool isValid = IsValidTopology(UnwrapShape(shape));
    const std::scoped_lock lock(measures.busy);
    measures.isValid = isValid;
    return isValid;
}

} // namespace

ValidationReport KernelAdapter::Validate(const Shape& shape) {
    ValidationReport report;
    if (shape.IsNull()) {
        report.isNull = true;
        report.isValid = false;
        report.message = "Shape is null";
        return report;
    }

    report.isNull = false;
    const TopoDS_Shape& s = UnwrapShape(shape);

    ShapeMap solids;
    ShapeMap faces;
    ShapeMap edges;
    TopExp::MapShapes(s, TopAbs_SOLID, solids);
    TopExp::MapShapes(s, TopAbs_FACE, faces);
    TopExp::MapShapes(s, TopAbs_EDGE, edges);

    report.solidCount = solids.Extent();
    report.faceCount = faces.Extent();
    report.edgeCount = edges.Extent();

    report.isValid = IsValidShape(shape);
    report.message = report.isValid ? "Valid B-Rep topology"
                                    : "BRepCheck_Analyzer reported invalid topology";
    return report;
}

Result<double> KernelAdapter::ComputeVolume(const Shape& shape) {
    if (shape.IsNull()) {
        return Result<double>::Failure("ComputeVolume: shape is null");
    }
    if (const auto known = VolumeOfCopy(shape)) {
        return Result<double>::Success(*known);
    }
    try {
        ShapeMeasures& measures = shape.Impl()->measures;
        const std::scoped_lock lock(measures.busy);
        if (!measures.volume) {
            measures.volume = VolumeProperties(UnwrapShape(shape)).Mass();
        }
        return Result<double>::Success(*measures.volume);
    } catch (const Standard_Failure& ex) {
        return Result<double>::Failure(FormatFailure("ComputeVolume", ex));
    }
}

Result<double> KernelAdapter::ComputeSurfaceArea(const Shape& shape) {
    if (shape.IsNull()) {
        return Result<double>::Failure("ComputeSurfaceArea: shape is null");
    }
    try {
        return Result<double>::Success(SurfaceProperties(UnwrapShape(shape)).Mass());
    } catch (const Standard_Failure& ex) {
        return Result<double>::Failure(FormatFailure("ComputeSurfaceArea", ex));
    }
}

Result<bool> KernelAdapter::SolidsOverlap(const Shape& a, const Shape& b) {
    const auto common = Boolean(a, b, BooleanOp::Common);
    if (!common) {
        return Result<bool>::Failure("SolidsOverlap: " + common.error);
    }
    const auto volume = ComputeVolume(common.value);
    const auto area = ComputeSurfaceArea(common.value);
    if (!volume || !area) {
        return Result<bool>::Failure("SolidsOverlap: could not measure the shared volume");
    }
    // Faces in contact can share a sliver as thin as the modelling tolerance. Twice the
    // volume over the area is the thickness of such a sliver.
    constexpr double kMinDepthMm = 1.0e-4;
    return Result<bool>::Success(
        area.value > 0.0 && 2.0 * std::abs(volume.value) / area.value > kMinDepthMm);
}

Result<BoundingBox> KernelAdapter::ComputeBoundingBox(const Shape& shape) {
    if (shape.IsNull()) {
        return Result<BoundingBox>::Failure("ComputeBoundingBox: shape is null");
    }
    if (const auto known = BoundsOfCopy(shape)) {
        return Result<BoundingBox>::Success(*known);
    }
    try {
        ShapeMeasures& measures = shape.Impl()->measures;
        const std::scoped_lock lock(measures.busy);
        if (!measures.whole) {
            measures.whole = BoundsOf(UnwrapShape(shape));
        }
        return Result<BoundingBox>::Success(*measures.whole);
    } catch (const Standard_Failure& ex) {
        return Result<BoundingBox>::Failure(FormatFailure("ComputeBoundingBox", ex));
    }
}

std::vector<FaceInfo> KernelAdapter::EnumerateFaces(const Shape& shape) {
    std::vector<FaceInfo> result;
    if (shape.IsNull()) {
        return result;
    }
    if (auto known = FacesOfCopy(shape)) {
        return std::move(*known);
    }
    // A shape never changes, and opening a file asks for its faces several times.
    ShapeMeasures& measures = shape.Impl()->measures;
    const std::scoped_lock lock(measures.busy);
    if (measures.faces) {
        return *measures.faces;
    }
    ShapeMap faceMap;
    TopExp::MapShapes(UnwrapShape(shape), TopAbs_FACE, faceMap);
    result.reserve(static_cast<std::size_t>(faceMap.Extent()));

    for (int i = 1; i <= faceMap.Extent(); ++i) {
        const TopoDS_Face face = TopoDS::Face(faceMap.FindKey(i));
        FaceInfo info;
        info.index = i - 1;

        GProp_GProps props;
        BRepGProp::SurfaceProperties(face, props);
        info.area = props.Mass();
        info.centroid = FromPnt(props.CentreOfMass());
        info.center = info.centroid;
        info.bounds = BoundsOf(face);
        if (IsMesh(WrapShape(face))) {
            result.push_back(info); // It has no direction or surface to describe.
            continue;
        }

        BRepAdaptor_Surface surf(face);
        info.surfaceType = ToSurfaceType(surf.GetType());
        if (surf.GetType() == GeomAbs_Plane) {
            if (const auto center = CenterInsideBorder(face, surf.Plane())) {
                info.center = FromPnt(*center);
            }
        }

        const double uMid = 0.5 * (surf.FirstUParameter() + surf.LastUParameter());
        const double vMid = 0.5 * (surf.FirstVParameter() + surf.LastVParameter());
        gp_Pnt p;
        gp_Vec n;
        BRepGProp_Face propFace(face);
        propFace.Normal(uMid, vMid, p, n);
        if (n.Magnitude() > kEps) {
            n.Normalize();
            info.normal = Vec3{n.X(), n.Y(), n.Z()};
        }
        result.push_back(info);
    }
    measures.faces = result;
    return result;
}

std::vector<EdgeInfo> KernelAdapter::EnumerateEdges(const Shape& shape) {
    std::vector<EdgeInfo> result;
    if (shape.IsNull()) {
        return result;
    }
    if (auto known = EdgesOfCopy(shape)) {
        return std::move(*known);
    }
    ShapeMeasures& measures = shape.Impl()->measures;
    const std::scoped_lock lock(measures.busy);
    if (measures.edges) {
        return *measures.edges;
    }
    ShapeMap edgeMap;
    TopExp::MapShapes(UnwrapShape(shape), TopAbs_EDGE, edgeMap);
    result.reserve(static_cast<std::size_t>(edgeMap.Extent()));

    for (int i = 1; i <= edgeMap.Extent(); ++i) {
        const TopoDS_Edge edge = TopoDS::Edge(edgeMap.FindKey(i));
        EdgeInfo info;
        info.index = i - 1;

        GProp_GProps props;
        BRepGProp::LinearProperties(edge, props);
        info.length = props.Mass();
        info.midpoint = FromPnt(props.CentreOfMass());
        info.bounds = BoundsOf(edge);

        if (!BRep_Tool::Degenerated(edge)) {
            const BRepAdaptor_Curve curve(edge);
            info.start = FromPnt(curve.Value(curve.FirstParameter()));
            info.end = FromPnt(curve.Value(curve.LastParameter()));
            info.closed = curve.Value(curve.FirstParameter())
                              .IsEqual(curve.Value(curve.LastParameter()), 1.0e-7);
            if (curve.GetType() == GeomAbs_Line) {
                info.curveType = EdgeCurveType::Line;
            } else if (curve.GetType() == GeomAbs_Circle) {
                const gp_Circ circle = curve.Circle();
                const gp_Dir axis = circle.Axis().Direction();
                info.curveType = EdgeCurveType::Circle;
                info.center = FromPnt(circle.Location());
                info.axis = Vec3{axis.X(), axis.Y(), axis.Z()};
                info.radius = circle.Radius();
            }
        }
        result.push_back(info);
    }
    measures.edges = result;
    return result;
}

Result<Shape> KernelAdapter::GetFaceSubShape(const Shape& shape, int faceIndex) {
    if (shape.IsNull()) {
        return Result<Shape>::Failure("GetFaceSubShape: shape is null");
    }
    ShapeMap faceMap;
    TopExp::MapShapes(UnwrapShape(shape), TopAbs_FACE, faceMap);
    if (faceIndex < 0 || faceIndex >= faceMap.Extent()) {
        return Result<Shape>::Failure("GetFaceSubShape: face index out of range");
    }
    return Result<Shape>::Success(WrapShape(faceMap.FindKey(faceIndex + 1)));
}

Result<Shape> KernelAdapter::GetEdgeSubShape(const Shape& shape, int edgeIndex) {
    if (shape.IsNull()) {
        return Result<Shape>::Failure("GetEdgeSubShape: shape is null");
    }
    ShapeMap edgeMap;
    TopExp::MapShapes(UnwrapShape(shape), TopAbs_EDGE, edgeMap);
    if (edgeIndex < 0 || edgeIndex >= edgeMap.Extent()) {
        return Result<Shape>::Failure("GetEdgeSubShape: edge index out of range");
    }
    return Result<Shape>::Success(WrapShape(edgeMap.FindKey(edgeIndex + 1)));
}

Result<std::vector<Vec3>> KernelAdapter::SampleEdge(
    const Shape& shape,
    int edgeIndex,
    double deflection) {
    using Points = Result<std::vector<Vec3>>;
    if (deflection <= kEps) {
        return Points::Failure("SampleEdge: deflection must be positive");
    }
    const auto sub = GetEdgeSubShape(shape, edgeIndex);
    if (!sub) {
        return Points::Failure(sub.error);
    }
    try {
        const TopoDS_Edge edge = TopoDS::Edge(UnwrapShape(sub.value));
        if (BRep_Tool::Degenerated(edge)) {
            return Points::Failure("SampleEdge: the edge has no length");
        }
        const BRepAdaptor_Curve curve(edge);
        const GCPnts_QuasiUniformDeflection sampler(curve, deflection);
        if (!sampler.IsDone() || sampler.NbPoints() < 2) {
            return Points::Failure("SampleEdge: could not sample the curve");
        }
        std::vector<Vec3> points;
        points.reserve(static_cast<std::size_t>(sampler.NbPoints()));
        for (int i = 1; i <= sampler.NbPoints(); ++i) {
            points.push_back(FromPnt(sampler.Value(i)));
        }
        return Points::Success(std::move(points));
    } catch (const Standard_Failure& ex) {
        return Points::Failure(FormatFailure("SampleEdge", ex));
    }
}

std::vector<SurfacePlace> KernelAdapter::SampleFace(const Shape& shape, int faceIndex, int rows) {
    std::vector<SurfacePlace> places;
    const auto sub = GetFaceSubShape(shape, faceIndex);
    if (!sub || rows < 1) {
        return places;
    }
    try {
        const TopoDS_Face face = TopoDS::Face(UnwrapShape(sub.value));
        if (BRep_Tool::Surface(face).IsNull()) {
            return places; // It has triangles only.
        }
        double u0 = 0.0;
        double u1 = 0.0;
        double v0 = 0.0;
        double v1 = 0.0;
        BRepTools::UVBounds(face, u0, u1, v0, v1);
        const BRepTopAdaptor_FClass2d inside(face, 1.0e-6);
        const BRepGProp_Face surface(face);
        for (int i = 0; i < rows; ++i) {
            for (int k = 0; k < rows; ++k) {
                const double u = u0 + (u1 - u0) * (i + 0.5) / rows;
                const double v = v0 + (v1 - v0) * (k + 0.5) / rows;
                gp_Pnt p;
                gp_Vec n;
                surface.Normal(u, v, p, n);
                if (n.Magnitude() > kEps && inside.Perform(gp_Pnt2d(u, v)) == TopAbs_IN) {
                    n.Normalize();
                    places.push_back({FromPnt(p), {n.X(), n.Y(), n.Z()}});
                }
            }
        }
    } catch (const Standard_Failure&) {
        places.clear();
    }
    return places;
}

void KernelAdapter::SilenceStdoutDiagnostics() {
    auto messenger = Message::DefaultMessenger();
    if (!messenger.IsNull()) {
        messenger->RemovePrinters(STANDARD_TYPE(Message_PrinterOStream));
        messenger->AddPrinter(new Message_PrinterOStream("cerr", true, Message_Warning));
    }
}

} // namespace spark3d::kernel
