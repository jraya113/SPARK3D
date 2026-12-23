#pragma once

#include "actor_cut.hpp"
#include "face_actor.hpp"
#include "spark3d/viewport/viewport_types.hpp"

#include <vtkSmartPointer.h>

#include <array>
#include <functional>
#include <memory>
#include <vector>

class vtkActor;
class vtkRenderer;

namespace spark3d::viewport {

/// The round number of mm, such as 1, 10 or 100, that a grid for a model of this size is spaced by.
[[nodiscard]] double GridStep(double modelSize);

/// The floor under the model: a plane with a grid, the mirrored model in it, and the shadow on it.
class GroundLayer {
public:
    explicit GroundLayer(vtkRenderer* renderer);
    ~GroundLayer();
    GroundLayer(const GroundLayer&) = delete;
    GroundLayer& operator=(const GroundLayer&) = delete;

    void Set(const GroundAndShadows& wanted);
    /// The bodies as they are drawn now. `isCutAway` says which of their points are left out.
    void SetBodies(std::vector<vtkSmartPointer<FaceActor>> bodies, const Cut& cut,
                   std::function<bool(const kernel::Vec3&)> isCutAway);
    /// Builds what has changed, and hides everything when the eye is below the floor. Called before each
    /// picture. True when something of the floor is in the picture.
    bool BeforeRender();
    /// The box around the floor: from low to high X, then Y, then Z.
    [[nodiscard]] std::array<double, 6> Box() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace spark3d::viewport
