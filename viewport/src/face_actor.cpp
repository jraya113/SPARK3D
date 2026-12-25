#include "face_actor.hpp"

#include <vtkDataObject.h>
#include <vtkMapper.h>
#include <vtkMatrix4x4.h>
#include <vtkObjectFactory.h>

#include <algorithm>
#include <utility>

namespace spark3d::viewport {

vtkStandardNewMacro(FaceActor);

vtkMTimeType FaceActor::ShownTime() {
    vtkMapper* mapper = GetMapper();
    const vtkMTimeType mapperTime = mapper ? mapper->GetMTime() : 0;
    if (mapper != mapperOfMesh_ || mapperTime != mapperTime_) {
        // Asking a mapper for its mesh is slow. It can only have another one after it changed.
        mapperOfMesh_ = mapper;
        mapperTime_ = mapperTime;
        mesh_ = mapper ? mapper->GetInputDataObject(0, 0) : nullptr;
    }
    vtkMatrix4x4* place = GetUserMatrix();
    return std::max({GetMTime(), mapperTime, mesh_ ? mesh_->GetMTime() : 0, place ? place->GetMTime() : 0});
}

double* FaceActor::GetBounds() {
    if (grouped_ && boundsTime_ != 0 && boundsTime_ == ShownTime()) {
        return Bounds;
    }
    double* box = vtkOpenGLActor::GetBounds();
    boundsTime_ = box ? ShownTime() : 0;
    return box;
}

void FaceActor::DrawDepth(vtkViewport* view) {
    const bool before = std::exchange(drawn_, true);
    const bool grouped = std::exchange(grouped_, false);
    vtkOpenGLActor::RenderOpaqueGeometry(view);
    drawn_ = before;
    grouped_ = grouped;
}

int FaceActor::RenderOpaqueGeometry(vtkViewport* view) {
    return drawn_ && !grouped_ ? vtkOpenGLActor::RenderOpaqueGeometry(view) : 0;
}

int FaceActor::RenderTranslucentPolygonalGeometry(vtkViewport* view) {
    return drawn_ && !grouped_ ? vtkOpenGLActor::RenderTranslucentPolygonalGeometry(view) : 0;
}

vtkTypeBool FaceActor::HasTranslucentPolygonalGeometry() {
    return drawn_ && !grouped_ ? vtkOpenGLActor::HasTranslucentPolygonalGeometry() : 0;
}

vtkTypeBool FaceActor::HasOpaqueGeometry() {
    return drawn_ && !grouped_ ? vtkOpenGLActor::HasOpaqueGeometry() : 0;
}

} // namespace spark3d::viewport
