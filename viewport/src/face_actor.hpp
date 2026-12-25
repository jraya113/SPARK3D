#pragma once

#include <vtkDataObject.h>
#include <vtkOpenGLActor.h>
#include <vtkSmartPointer.h>

namespace spark3d::viewport {

/// The faces or the edges of a body. They can be left out of the picture and still be framed, picked and drawn into
/// the depth buffer, so that they cover the lines behind them.
class FaceActor : public vtkOpenGLActor {
public:
    static FaceActor* New();
    vtkTypeMacro(FaceActor, vtkOpenGLActor)
    FaceActor(const FaceActor&) = delete;
    FaceActor& operator=(const FaceActor&) = delete;

    void SetDrawn(bool on) {
        if (drawn_ != on) {
            drawn_ = on;
            Modified(); // BodyGroups looks for changes by their time.
        }
    }
    [[nodiscard]] bool IsDrawn() const { return drawn_; }
    /// Another actor draws them together with those of other bodies, see BodyGroups.
    void SetGrouped(bool on) { grouped_ = on; }
    [[nodiscard]] bool IsGrouped() const { return grouped_; }
    /// When something that shows last changed.
    [[nodiscard]] vtkMTimeType ShownTime();
    /// VTK asks for the box several times in each picture and goes through the whole pipeline each time.
    using vtkOpenGLActor::GetBounds;
    double* GetBounds() override;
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
    bool grouped_ = false;
    vtkMapper* mapperOfMesh_ = nullptr; // Only to compare
    vtkMTimeType mapperTime_ = 0;
    vtkSmartPointer<vtkDataObject> mesh_;
    vtkMTimeType boundsTime_ = 0; // Of the box in Bounds. 0: none
};

} // namespace spark3d::viewport
