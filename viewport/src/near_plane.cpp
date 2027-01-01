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

void MakeRoomForGround(vtkRenderer* renderer, const std::array<double, 6>& floor) {
    vtkCamera* camera = renderer->GetActiveCamera();
    const double level = floor[4];
    std::array<double, 3> eye{};
    std::array<double, 3> forward{};
    std::array<double, 2> range{};
    camera->GetPosition(eye.data());
    camera->GetDirectionOfProjection(forward.data());
    camera->GetClippingRange(range.data());
    const auto depthOf = [&](double x, double y, double z) {
        return (x - eye[0]) * forward[0] + (y - eye[1]) * forward[1] + (z - eye[2]) * forward[2];
    };
    double closest = range[0];
    double farthest = range[1];
    for (std::size_t i = 0; i < 4; ++i) {
        farthest = std::max(farthest, depthOf(floor[i % 2], floor[2 + i / 2], level));
    }
    const int* size = renderer->GetSize();
    for (const double x : {0.0, 0.5, 1.0}) {
        const auto world = [&](double z) {
            renderer->SetDisplayPoint(x * size[0], 0.0, z);
            renderer->DisplayToWorld();
            std::array<double, 4> p{};
            renderer->GetWorldPoint(p.data());
            return std::array<double, 3>{p[0] / p[3], p[1] / p[3], p[2] / p[3]};
        };
        const auto a = world(0.0);
        const auto b = world(1.0);
        if (std::abs(b[2] - a[2]) < 1.0e-9) {
            continue;
        }
        const double t = (level - a[2]) / (b[2] - a[2]);
        const std::array<double, 3> p{a[0] + t * (b[0] - a[0]), a[1] + t * (b[1] - a[1]), level};
        const double reach = 0.5 * (floor[1] - floor[0]);
        const double depth = depthOf(p[0], p[1], p[2]);
        if (std::hypot(p[0] - 0.5 * (floor[0] + floor[1]), p[1] - 0.5 * (floor[2] + floor[3])) < 1.2 * reach) {
            closest = std::min(closest, 0.95 * depth);
        } else if (camera->GetParallelProjection() != 0 || depth > 0.0) {
            // The border of the floor is in sight.
            for (int i = 0; i < 24; ++i) {
                const double angle = 2.0 * vtkMath::Pi() * i / 24.0;
                const double edge = depthOf(0.5 * (floor[0] + floor[1]) + reach * std::cos(angle),
                                            0.5 * (floor[2] + floor[3]) + reach * std::sin(angle), level);
                closest = std::min(closest, camera->GetParallelProjection() != 0 ? edge : std::max(edge, 0.05 * range[0]));
            }
        }
    }
    if (camera->GetParallelProjection() == 0) {
        closest = std::max(closest, 1.0e-3 * farthest);
    }
    camera->SetClippingRange(closest, farthest);
}

} // namespace spark3d::viewport
