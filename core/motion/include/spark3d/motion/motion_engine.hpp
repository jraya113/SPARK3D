#pragma once

#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/motion/motion_scene.hpp"

#include <memory>

namespace spark3d::motion {

/// Moves the bodies of a scene through time.
class IMotionEngine {
public:
    IMotionEngine() = default;
    virtual ~IMotionEngine() = default;
    IMotionEngine(const IMotionEngine&) = delete;
    IMotionEngine& operator=(const IMotionEngine&) = delete;
    IMotionEngine(IMotionEngine&&) = delete;
    IMotionEngine& operator=(IMotionEngine&&) = delete;

    /// Goes on by this time. Fails when the parts jam so that no motion can be found.
    [[nodiscard]] virtual kernel::Result<bool> Advance(double seconds) = 0;
    [[nodiscard]] virtual Moment Now() const = 0;
    /// In how many ways the bodies can move at the beginning.
    [[nodiscard]] virtual int Freedom() const = 0;

    // While it runs
    virtual void SetGravity(const Vec3& mmPerSecond2) = 0;
    virtual void SetCollides(bool collides) = 0;
    /// Pulls a body by a point of the model towards another one, until Release.
    virtual void Grab(std::size_t body, const Vec3& point) = 0;
    virtual void PullTo(const Vec3& target) = 0;
    virtual void Release() = 0;
};

/// Fails when a value of the scene cannot work, such as a motor on a joint that is held.
[[nodiscard]] kernel::Result<std::unique_ptr<IMotionEngine>> MakeMotionEngine(Scene scene);

} // namespace spark3d::motion
