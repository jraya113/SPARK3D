#include "grid_layer.hpp"

#include "ground_layer.hpp"

#include <vtkProperty.h>
#include <vtkRenderer.h>

#include <cmath>
#include <vector>

namespace spark3d::viewport {

GridLayer::GridLayer(vtkRenderer* renderer) {
    lines_.actor->GetProperty()->SetColor(0.80, 0.82, 0.85);
    axes_.actor->GetProperty()->SetColor(0.62, 0.65, 0.70);
    renderer->AddActor(lines_.actor);
    renderer->AddActor(axes_.actor);
    // The grid must neither shrink the model when fitting the view nor hide its base.
    lines_.actor->UseBoundsOff();
    axes_.actor->UseBoundsOff();
}

void GridLayer::SetVisible(bool on) {
    lines_.actor->SetVisibility(on ? 1 : 0);
    axes_.actor->SetVisibility(on ? 1 : 0);
}

void GridLayer::SetPlane(const kernel::Plane3& plane) {
    plane_ = plane;
    size_ = 0.0; // Draws it again
}

void GridLayer::Fit(double reach) {
    const double step = GridStep(reach);
    const double size = step * std::ceil(3.0 * reach / step);
    if (size == size_) {
        return;
    }
    size_ = size;
    const auto at = [this](double u, double v) {
        const auto& [origin, n, x] = plane_;
        const kernel::Vec3 y{n.y * x.z - n.z * x.y, n.z * x.x - n.x * x.z, n.x * x.y - n.y * x.x};
        return kernel::Vec3{origin.x + u * x.x + v * y.x, origin.y + u * x.y + v * y.y, origin.z + u * x.z + v * y.z};
    };
    std::vector<std::vector<kernel::Vec3>> lines;
    const int count = static_cast<int>(std::lround(size / step));
    for (int i = -count; i <= count; ++i) {
        if (i != 0) {
            lines.push_back({at(i * step, -size), at(i * step, size)});
            lines.push_back({at(-size, i * step), at(size, i * step)});
        }
    }
    lines_.SetLines(lines);
    axes_.SetLines({{at(0.0, -size), at(0.0, size)}, {at(-size, 0.0), at(size, 0.0)}});
}

} // namespace spark3d::viewport
