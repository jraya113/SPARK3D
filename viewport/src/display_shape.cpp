#include "display_shape.hpp"

#include "pick_shapes.hpp"
#include "spark3d/kernel/occt_shape.hpp"

#include <BRepBuilderAPI_Copy.hxx>
#include <BRepMesh_IncrementalMeshFactory.hxx>
#include <BRep_CurveRepresentation.hxx>
#include <BRep_TEdge.hxx>
#include <BRep_Tool.hxx>
#include <Geom_BSplineSurface.hxx>
#include <IVtkOCC_Shape.hxx>
#include <IVtkTools_DisplayModeFilter.hxx>
#include <IVtkTools_ShapeDataSource.hxx>
#include <IVtkVTK_ShapeData.hxx>
#include <IVtk_Types.hxx>
#include <Standard_Failure.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <gp_Pnt.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec.hxx>
#include <vtkAlgorithm.h>
#include <vtkCellData.h>
#include <vtkDataArray.h>
#include <vtkFloatArray.h>
#include <vtkIdTypeArray.h>
#include <vtkNew.h>
#include <vtkPointData.h>
#include <vtkPoints.h>
#include <vtkPolyData.h>
#include <vtkPolyDataNormals.h>

#include <algorithm>
#include <unordered_set>

namespace spark3d::viewport {

TopoDS_Shape CopyForDisplay(const kernel::Shape& shape) {
    const TopoDS_Shape& source = kernel::OcctShape(shape);
    if (source.IsNull()) {
        return TopoDS_Shape();
    }
    try {
        return BRepBuilderAPI_Copy(source, false, false).Shape();
    } catch (const Standard_Failure&) {
        return TopoDS_Shape();
    }
}

void EnsureMesher() {
    if (BRepMesh_DiscretAlgoFactory::DefaultFactory().IsNull()) {
        // The constructor registers the object, and the registry keeps it.
        const opencascade::handle<BRepMesh_DiscretAlgoFactory> mesher = new BRepMesh_IncrementalMeshFactory();
    }
}

vtkSmartPointer<vtkPolyData> MovedMesh(vtkPolyData* mesh, const gp_Trsf& to) {
    auto moved = vtkSmartPointer<vtkPolyData>::New();
    moved->ShallowCopy(mesh);
    const auto move = [&to](vtkDataArray* from, bool isDirection) {
        vtkNew<vtkFloatArray> out;
        out->SetName(from->GetName());
        out->SetNumberOfComponents(3);
        out->SetNumberOfTuples(from->GetNumberOfTuples());
        float* next = out->GetPointer(0);
        Point p{};
        for (vtkIdType i = 0; i < from->GetNumberOfTuples(); ++i) {
            from->GetTuple(i, p.data());
            gp_XYZ at(p[0], p[1], p[2]);
            if (isDirection) {
                at.Multiply(to.HVectorialPart());
            } else {
                to.Transforms(at);
            }
            for (int axis = 1; axis <= 3; ++axis) {
                *next++ = static_cast<float>(at.Coord(axis));
            }
        }
        return vtkSmartPointer<vtkFloatArray>(out);
    };
    if (mesh->GetPoints()) {
        vtkNew<vtkPoints> points;
        points->SetData(move(mesh->GetPoints()->GetData(), false));
        moved->SetPoints(points);
    }
    if (auto* normals = mesh->GetPointData()->GetNormals()) {
        moved->GetPointData()->SetNormals(move(normals, true));
    }
    return moved;
}

vtkSmartPointer<vtkAlgorithm> FacesOf(IVtkTools_ShapeDataSource* source, bool isMesh) {
    // Shaded B-Rep face pipeline (polygon offset +1.0 to sit behind edges)
    vtkNew<IVtkTools_DisplayModeFilter> shaded;
    shaded->SetInputConnection(source->GetOutputPort());
    shaded->SetDisplayMode(DM_Shading);
    shaded->SetSmoothShading(true);
    if (!isMesh) {
        return shaded.Get();
    }
    // The triangles of a mesh share their corners, so without this its sharp edges would look round.
    vtkNew<vtkPolyDataNormals> normals;
    normals->SetInputConnection(shaded->GetOutputPort());
    normals->SetFeatureAngle(30.0); // As the lines of BodyLines
    normals->SplittingOn();
    normals->ConsistencyOff();
    return normals.Get();
}

bool IsContinued(const TopoDS_Edge& edge) {
    if (BRep_Tool::MaxContinuity(edge) != GeomAbs_CN) {
        return false;
    }
    const auto& lines = Handle(BRep_TEdge)::DownCast(edge.TShape())->Curves();
    return std::any_of(lines.begin(), lines.end(), [](const auto& line) {
        return line->IsRegularity() && line->Continuity() == GeomAbs_CN && !line->Surface().IsNull() &&
               line->Surface()->IsKind(STANDARD_TYPE(Geom_BSplineSurface));
    });
}

namespace {

/// Turns the edges of `IsContinued` into seams, which are not drawn.
void MarkContinuedEdges(IVtkTools_ShapeDataSource* source) {
    source->Update();
    const auto& shape = source->GetShape();
    vtkPolyData* mesh = source->GetOutput();
    auto* types = vtkArrayDownCast<vtkIdTypeArray>(mesh->GetCellData()->GetArray(IVtkVTK_ShapeData::ARRNAME_MESH_TYPES()));
    const auto* parts = vtkArrayDownCast<vtkIdTypeArray>(mesh->GetCellData()->GetArray(IVtkVTK_ShapeData::ARRNAME_SUBSHAPE_IDS()));
    if (shape.IsNull() || types == nullptr || parts == nullptr) {
        return;
    }
    std::unordered_set<vtkIdType> continued;
    for (TopExp_Explorer it(shape->GetShape(), TopAbs_EDGE); it.More(); it.Next()) {
        if (IsContinued(TopoDS::Edge(it.Current()))) {
            continued.insert(shape->GetSubShapeId(it.Current()));
        }
    }
    for (vtkIdType i = 0; !continued.empty() && i < types->GetNumberOfValues(); ++i) {
        if (types->GetValue(i) == MT_SharedEdge && continued.contains(parts->GetValue(i))) {
            types->SetValue(i, MT_SeamEdge);
        }
    }
}

} // namespace

vtkSmartPointer<vtkAlgorithm> EdgesOf(IVtkTools_ShapeDataSource* source) {
    MarkContinuedEdges(source);
    // Crisp topological edge overlay (negative polygon offset to prevent Z-fighting)
    vtkNew<IVtkTools_DisplayModeFilter> wire;
    wire->SetInputConnection(source->GetOutputPort());
    wire->SetDisplayMode(DM_Wireframe);
    // Only real edges: no helper lines across faces and no seams around cylinders.
    auto edgeTypes = wire->MeshTypesForMode(DM_Wireframe);
    edgeTypes.Remove(MT_IsoLine);
    edgeTypes.Remove(MT_SeamEdge);
    wire->SetMeshTypesForMode(DM_Wireframe, edgeTypes);
    return wire.Get();
}

} // namespace spark3d::viewport
