#pragma once

#include "spark3d/viewport/viewport_types.hpp"

#include <vtkSmartPointer.h>

class vtkActor;
class vtkTexture;

namespace spark3d::viewport {

enum class FaceLook {
    Plain,
    None,
    Realistic,
    Gray,
    Watercolor,
    Pencil,
    Technical,
};

enum class HiddenLines {
    None,
    Solid,
    Dashed,
};

/// What a visual style is made of.
struct StyleParts {
    FaceLook faces = FaceLook::Plain;
    bool edges = false;    // The edges that belong to a body
    bool outlines = false; // Visible edges with the outlines of round faces
    HiddenLines hidden = HiddenLines::None;
    bool paper = false; // In place of the background
};

[[nodiscard]] StyleParts PartsOf(DisplayMode mode) noexcept;

/// Colors the faces with a shader of their own, or as usual for the looks that need none.
void ShadeFaces(vtkActor* actor, FaceLook look);

/// Paper to draw on, light and with a fine grain.
[[nodiscard]] vtkSmartPointer<vtkTexture> MakePaper();

} // namespace spark3d::viewport
