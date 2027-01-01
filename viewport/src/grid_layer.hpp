#pragma once

#include "line_actor.hpp"
#include "spark3d/kernel/kernel_types.hpp"

class vtkRenderer;

namespace spark3d::viewport {

/// The grid of the light background.
class GridLayer {
public:
    explicit GridLayer(vtkRenderer* renderer);

    void SetVisible(bool on);
    /// Takes effect with the next Fit.
    void SetPlane(const kernel::Plane3& plane);
    /// Makes the grid large enough for a model that reaches this far from the origin.
    void Fit(double reach);

private:
    LineActor lines_;
    LineActor axes_;
    double size_ = 0.0;
    kernel::Plane3 plane_;
};

} // namespace spark3d::viewport
