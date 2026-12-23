#include "spark3d/kernel/bonded_area.hpp"

#include "occt_helpers.hpp"

#include <BRepAdaptor_Surface.hxx>
#include <BRepAlgoAPI_Common.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepBuilderAPI_Transform.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepGProp.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <GProp_GProps.hxx>
#include <Poly_Triangulation.hxx>
#include <Standard_Failure.hxx>
#include <TopExp.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Face.hxx>
#include <gp_Pln.hxx>
#include <gp_Trsf.hxx>

#include <algorithm>
#include <cmath>
#include <optional>

namespace spark3d::kernel {

namespace {

constexpr double kTouch = 1.0e-4;      // Faces that overlap by less than this still touch
constexpr double kPieces = 800.0;      // Of a face that is not flat, about. More in one with narrow triangles

double AreaOf(const TopoDS_Shape& shape) {
    GProp_GProps properties;
    BRepGProp::SurfaceProperties(shape, properties);
    return std::abs(properties.Mass());
}

/// The plane of a flat face, with its normal out of the body.
std::optional<gp_Pln> FlatPlane(const TopoDS_Face& face) {
    const BRepAdaptor_Surface surface(face);
    if (surface.GetType() != GeomAbs_Plane) {
        return std::nullopt;
    }
    gp_Pln plane = surface.Plane();
    gp_Dir normal = plane.Axis().Direction();
    if (!plane.Direct()) {
        normal.Reverse();
    }
    if (face.Orientation() == TopAbs_REVERSED) {
        normal.Reverse();
    }
    return gp_Pln(plane.Location(), normal);
}

struct Sum {
    double area = 0.0;
    double gapTimesArea = 0.0;
    void Add(double part, double gap) {
        area += part;
        gapTimesArea += part * gap;
    }
};

void AddFlat(const TopoDS_Face& face, const gp_Pln& plane, const ShapeMap& others, double mostGap, Sum& sum) {
    const gp_Vec out(plane.Axis().Direction());
    for (int i = 1; i <= others.Extent(); ++i) {
        const TopoDS_Face& other = TopoDS::Face(others.FindKey(i));
        const auto facing = FlatPlane(other);
        if (!facing || facing->Axis().Direction().Dot(plane.Axis().Direction()) > -1.0 + 1.0e-8) {
            continue;
        }
        const double gap = gp_Vec(plane.Location(), facing->Location()).Dot(out);
        if (gap < -kTouch || gap > mostGap + kTouch) {
            continue;
        }
        gp_Trsf onto;
        onto.SetTranslation(out * -gap);
        BRepAlgoAPI_Common common(BRepBuilderAPI_Copy(face).Shape(), BRepBuilderAPI_Transform(other, onto, true).Shape());
        if (common.IsDone() && !common.Shape().IsNull()) {
            sum.Add(AreaOf(common.Shape()), std::max(gap, 0.0));
        }
    }
}

/// Splits a triangle until its sides are shorter than `small`, and measures the middle of each piece.
void AddTriangle(const gp_Pnt& a, const gp_Pnt& b, const gp_Pnt& c, double small, double mostGap, const TopoDS_Shape& other, Sum& sum) {
    const double area = 0.5 * gp_Vec(a, b).Crossed(gp_Vec(a, c)).Magnitude();
    const double ab = a.SquareDistance(b);
    const double bc = b.SquareDistance(c);
    const double ca = c.SquareDistance(a);
    if (std::max({ab, bc, ca}) > small * small) {
        if (ab >= bc && ab >= ca) {
            const gp_Pnt middle((a.XYZ() + b.XYZ()) * 0.5);
            AddTriangle(a, middle, c, small, mostGap, other, sum);
            AddTriangle(middle, b, c, small, mostGap, other, sum);
        } else if (bc >= ca) {
            const gp_Pnt middle((b.XYZ() + c.XYZ()) * 0.5);
            AddTriangle(a, b, middle, small, mostGap, other, sum);
            AddTriangle(a, middle, c, small, mostGap, other, sum);
        } else {
            const gp_Pnt middle((c.XYZ() + a.XYZ()) * 0.5);
            AddTriangle(a, b, middle, small, mostGap, other, sum);
            AddTriangle(middle, b, c, small, mostGap, other, sum);
        }
        return;
    }
    const gp_Pnt at((a.XYZ() + b.XYZ() + c.XYZ()) / 3.0);
    BRepExtrema_DistShapeShape distance(BRepBuilderAPI_MakeVertex(at).Vertex(), other);
    if (distance.IsDone() && distance.NbSolution() > 0 && distance.Value() <= mostGap) {
        sum.Add(area, distance.Value());
    }
}

void AddRound(const TopoDS_Face& face, const TopoDS_Shape& shell, double mostGap, Sum& sum) {
    const double whole = AreaOf(face);
    const TopoDS_Shape copy = BRepBuilderAPI_Copy(face).Shape(); // Its mesh is only for this
    const double deviation = std::max(1.0e-3, 0.002 * std::sqrt(whole));
    BRepMesh_IncrementalMesh(copy, deviation, false, 0.1);
    TopLoc_Location at;
    const auto mesh = BRep_Tool::Triangulation(TopoDS::Face(copy), at);
    if (mesh.IsNull()) {
        return;
    }
    Sum part;
    double meshed = 0.0;
    const double small = std::sqrt(whole / kPieces);
    for (int i = 1; i <= mesh->NbTriangles(); ++i) {
        int corners[3];
        mesh->Triangle(i).Get(corners[0], corners[1], corners[2]);
        const gp_Pnt a = mesh->Node(corners[0]).Transformed(at);
        const gp_Pnt b = mesh->Node(corners[1]).Transformed(at);
        const gp_Pnt c = mesh->Node(corners[2]).Transformed(at);
        meshed += 0.5 * gp_Vec(a, b).Crossed(gp_Vec(a, c)).Magnitude();
        AddTriangle(a, b, c, small, mostGap + deviation, shell, part);
    }
    if (part.area > 0.0 && meshed > 0.0) {
        sum.Add(whole * part.area / meshed, part.gapTimesArea / part.area); // The flat triangles are a little smaller.
    }
}

} // namespace

Result<BondedArea> FindBondedArea(const Shape& body, const std::vector<int>& faces, const Shape& other, double mostGap) {
    using Out = Result<BondedArea>;
    if (body.IsNull() || other.IsNull() || mostGap < 0.0) {
        return Out::Failure("Two bodies and the widest gap between them are needed");
    }
    try {
        ShapeMap mine;
        ShapeMap others;
        TopExp::MapShapes(UnwrapShape(body), TopAbs_FACE, mine);
        TopExp::MapShapes(UnwrapShape(other), TopAbs_FACE, others);
        TopoDS_Compound shell; // Without the solid, whose inside has no distance
        BRep_Builder builder;
        builder.MakeCompound(shell);
        for (int i = 1; i <= others.Extent(); ++i) {
            builder.Add(shell, others.FindKey(i));
        }
        Sum sum;
        for (const int index : faces) {
            if (index < 0 || index >= mine.Extent()) {
                return Out::Failure("The face does not exist any more");
            }
            const TopoDS_Face& face = TopoDS::Face(mine.FindKey(index + 1));
            if (const auto plane = FlatPlane(face)) {
                AddFlat(face, *plane, others, mostGap, sum);
            } else {
                AddRound(face, shell, mostGap, sum);
            }
        }
        return Out::Success({sum.area, sum.area > 0.0 ? sum.gapTimesArea / sum.area : 0.0});
    } catch (const Standard_Failure&) {
        return Out::Failure("The area between these faces cannot be measured");
    }
}

} // namespace spark3d::kernel
