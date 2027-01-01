#pragma once

#include "face_actor.hpp"
#include "line_layer.hpp"
#include "pick_shapes.hpp"
#include "spark3d/viewport/model_scene.hpp"

#include <IVtkOCC_Shape.hxx>
#include <IVtkTools_ShapeDataSource.hxx>
#include <TopoDS_Shape.hxx>
#include <vtkActor.h>
#include <vtkPolyData.h>
#include <vtkPolyDataMapper.h>
#include <vtkSmartPointer.h>

#include <array>
#include <memory>
#include <optional>
#include <vector>

namespace spark3d::viewport {

/// What all copies of one part share in the picture.
struct SharedLook {
    kernel::Shape original; // Kept alive so a new shape can never reuse its address
    TopoDS_Shape occtShape; // With its triangles
    vtkSmartPointer<vtkPolyData> faces;
    vtkSmartPointer<vtkPolyData> edges;
};

/// A body as it is drawn.
struct BodyRenderEntry {
    kernel::Shape source; // Kept alive so a new shape can never reuse its address
    std::shared_ptr<const SharedLook> shared; // With the other copies of a part, or null
    TopoDS_Shape occtShape;
    IVtkOCC_Shape::Handle ivtkShape;
    vtkSmartPointer<IVtkTools_ShapeDataSource> dataSource;
    vtkSmartPointer<vtkPolyDataMapper> shadedMapper;
    vtkSmartPointer<FaceActor> shadedActor;
    vtkSmartPointer<vtkPolyDataMapper> edgeMapper;
    vtkSmartPointer<FaceActor> edgeActor;
    vtkSmartPointer<vtkActor> cutActor; // The cut surface of a section, or null
    vtkSmartPointer<vtkActor> cutBorder; // The lines around it, or null
    std::vector<DecalLook> decals;       // Pictures on its faces, as drawn
    std::vector<vtkSmartPointer<vtkActor>> decalActors;
    std::vector<double> decalOpacities; // Of each actor, on a solid body
    double opacity = 1.0;               // Of the material
    bool faded = false;
    ShapeIndexedMap faceMap;
    ShapeIndexedMap edgeMap;
    ShapeIndexedMap vertexMap;
    std::vector<Point> corners;               // Of `vertexMap`, where the body itself is
    std::shared_ptr<const PickShapes> shapes; // Made when they are first needed
    std::vector<document::FaceRef> faceRefs;
    std::vector<document::EdgeRef> edgeRefs;
    std::vector<document::NotedThread> threads;
    std::vector<kernel::WeldSection> bead;
    bool hasOverlay = false;
    bool isMesh = false; // Triangles without surfaces
    bool isSurface = false; // Without a volume
    bool isChange = false;  // Material that a preview adds or removes, in a color of its own
    std::optional<std::array<double, 3>> tint; // Of a new body in a preview
    std::shared_ptr<const BodyLines> lines; // Made when a visual style needs them
};

} // namespace spark3d::viewport
