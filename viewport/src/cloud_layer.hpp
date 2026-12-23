#pragma once

#include "actor_cut.hpp"
#include "spark3d/viewport/viewport_types.hpp"

#include <memory>
#include <vector>

class vtkRenderer;

namespace spark3d::viewport {

/// The points of 3D scanners. They only show where something is: nothing can select them.
class CloudLayer {
public:
    explicit CloudLayer(vtkRenderer* renderer);
    ~CloudLayer();
    CloudLayer(const CloudLayer&) = delete;
    CloudLayer& operator=(const CloudLayer&) = delete;

    /// Keeps what is on the graphics card for points that are the same object as before.
    void Set(const std::vector<PointCloudGeometry>& clouds);
    void SetCut(const Cut& cut);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace spark3d::viewport
