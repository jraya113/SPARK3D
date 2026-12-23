#pragma once

#include "face_actor.hpp"
#include "spark3d/kernel/kernel_types.hpp"

#include <vtkSmartPointer.h>

#include <functional>
#include <memory>
#include <vector>

class vtkRenderer;

namespace spark3d::viewport {

/// The shadows that bodies throw on themselves and on each other, and the darker corners and cavities.
///
/// Both come from pictures of how deep the model is, as seen from the sun and from all around it. They
/// only change with the model, not with the camera.
class ShadowMaps {
public:
    explicit ShadowMaps(vtkRenderer* renderer);
    ~ShadowMaps();
    ShadowMaps(const ShadowMaps&) = delete;
    ShadowMaps& operator=(const ShadowMaps&) = delete;

    void Set(bool object, bool ambient);
    /// The bodies as they are drawn now. `isCutAway` says which of their points are left out. Null for none.
    void SetBodies(std::vector<vtkSmartPointer<FaceActor>> bodies, std::function<bool(const kernel::Vec3&)> isCutAway);
    /// Builds what has changed, and tells the shaders where the camera is. Called before each picture.
    void BeforeRender();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace spark3d::viewport
