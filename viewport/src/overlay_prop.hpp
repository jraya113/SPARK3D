#pragma once

#include <vtkProp.h>

#include <functional>

namespace spark3d::viewport {

/// Draws nothing by itself but calls back when VTK draws on top of the finished picture.
class OverlayProp : public vtkProp {
public:
    static OverlayProp* New();
    vtkTypeMacro(OverlayProp, vtkProp)
    OverlayProp(const OverlayProp&) = delete;
    OverlayProp& operator=(const OverlayProp&) = delete;

    std::function<void(vtkViewport*)> draw;

    int RenderOverlay(vtkViewport* view) override;

protected:
    OverlayProp() = default;
    ~OverlayProp() override = default;
};

} // namespace spark3d::viewport
