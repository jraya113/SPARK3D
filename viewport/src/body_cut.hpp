#pragma once

#include "actor_cut.hpp"
#include "scene_body.hpp"

class vtkRenderer;

namespace spark3d::viewport {

/// Cuts one body open at the section planes, and fills the cut.
void CutBody(BodyRenderEntry& entry, vtkRenderer* renderer, const Cut& cut, DisplayMode mode);
/// Takes the cut surface out of the picture.
void RemoveCut(BodyRenderEntry& entry, vtkRenderer* renderer);
void ShowCut(const BodyRenderEntry& entry, bool on, DisplayMode mode);
void ColorCut(const BodyRenderEntry& entry, DisplayMode mode);

} // namespace spark3d::viewport
