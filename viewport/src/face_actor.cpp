#include "face_actor.hpp"

#include <vtkObjectFactory.h>

#include <utility>

namespace spark3d::viewport {

vtkStandardNewMacro(FaceActor);

void FaceActor::DrawDepth(vtkViewport* view) {
    const bool before = std::exchange(drawn_, true);
    vtkOpenGLActor::RenderOpaqueGeometry(view);
    drawn_ = before;
}

int FaceActor::RenderOpaqueGeometry(vtkViewport* view) {
    return drawn_ ? vtkOpenGLActor::RenderOpaqueGeometry(view) : 0;
}

int FaceActor::RenderTranslucentPolygonalGeometry(vtkViewport* view) {
    return drawn_ ? vtkOpenGLActor::RenderTranslucentPolygonalGeometry(view) : 0;
}

vtkTypeBool FaceActor::HasTranslucentPolygonalGeometry() {
    return drawn_ ? vtkOpenGLActor::HasTranslucentPolygonalGeometry() : 0;
}

vtkTypeBool FaceActor::HasOpaqueGeometry() {
    return drawn_ ? vtkOpenGLActor::HasOpaqueGeometry() : 0;
}

} // namespace spark3d::viewport
