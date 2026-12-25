#include "near_plane.hpp"

#include <vtkCamera.h>
#include <vtkMath.h>
#include <vtkProp.h>
#include <vtkPropCollection.h>
#include <vtkRenderer.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>

namespace spark3d::viewport {

void RaiseNearPlane(vtkRenderer* renderer) {
    vtkCamera* camera = renderer->GetActiveCamera();
    const int* size = renderer->GetSize();
    if (camera->GetParallelProjection() != 0 || size[0] <= 0 || size[1] <= 0) {
        return;
    }
    std::array<double, 3> eye{};
    camera->GetPosition(eye.data());
    double nearest = std::numeric_limits<double>::max();
    vtkPropCollection* props = renderer->GetViewProps();
    vtkCollectionSimpleIterator at{};
    props->InitTraversal(at);
    while (vtkProp* prop = props->GetNextProp(at)) {
        const double* box = prop->GetVisibility() != 0 && prop->GetUseBounds() ? prop->GetBounds() : nullptr;
        if (box == nullptr || vtkMath::AreBoundsInitialized(box) == 0) {
            continue;
        }
        std::array<double, 3> away{}; // From the camera to the nearest point of the box
        for (std::size_t i = 0; i < 3; ++i) {
            away[i] = std::max({box[2 * i] - eye[i], eye[i] - box[2 * i + 1], 0.0});
        }
        nearest = std::min(nearest, std::hypot(away[0], away[1], away[2]));
    }
    if (nearest == std::numeric_limits<double>::max()) {
        return;
    }
    // Seen in a corner of the picture, a point has the least depth for its distance. Arrows and other
    // things without bounds stand in front of the bodies, so there is room for them.
    constexpr double kRoom = 0.25;
    const double up = std::tan(0.5 * vtkMath::RadiansFromDegrees(camera->GetViewAngle()));
    const double side = up * std::max(1.0, static_cast<double>(size[0]) / size[1]);
    const double depth = kRoom * nearest / std::hypot(1.0, up, side);
    std::array<double, 2> range{};
    camera->GetClippingRange(range.data());
    if (depth > range[0] && depth < range[1]) {
        camera->SetClippingRange(depth, range[1]);
    }
}

} // namespace spark3d::viewport
