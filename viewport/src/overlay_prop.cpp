#include "overlay_prop.hpp"

#include <vtkObjectFactory.h>

namespace spark3d::viewport {

vtkStandardNewMacro(OverlayProp);

int OverlayProp::RenderOverlay(vtkViewport* view) {
    if (draw) {
        draw(view);
    }
    return draw ? 1 : 0;
}

} // namespace spark3d::viewport
