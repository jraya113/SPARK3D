#pragma once

#include <vtkOpenGLActor.h>

namespace spark3d::viewport {

/// The faces of a body. They can be left out of the picture and still be framed, picked and drawn into
/// the depth buffer, so that they cover the lines behind them.
class FaceActor : public vtkOpenGLActor {
public:
    static FaceActor* New();
    vtkTypeMacro(FaceActor, vtkOpenGLActor)
    FaceActor(const FaceActor&) = delete;
    FaceActor& operator=(const FaceActor&) = delete;

    void SetDrawn(bool on) { drawn_ = on; }
    [[nodiscard]] bool IsDrawn() const { return drawn_; }
    /// Draws them although they are left out. The caller has turned the colors off.
    void DrawDepth(vtkViewport* view);

    int RenderOpaqueGeometry(vtkViewport* view) override;
    int RenderTranslucentPolygonalGeometry(vtkViewport* view) override;
    vtkTypeBool HasTranslucentPolygonalGeometry() override;
    vtkTypeBool HasOpaqueGeometry() override;

protected:
    FaceActor() = default;
    ~FaceActor() override = default;

private:
    bool drawn_ = true;
};

} // namespace spark3d::viewport
