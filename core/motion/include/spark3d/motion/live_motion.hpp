#pragma once

#include "spark3d/motion/study_scene.hpp"

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace spark3d::motion {

/// Lets an assembly go in real time, on a thread of its own. Every function may be called from the window.
class LiveMotion {
public:
    /// Starts at once.
    [[nodiscard]] static kernel::Result<std::unique_ptr<LiveMotion>> Start(StudyScene model);
    ~LiveMotion();
    LiveMotion(const LiveMotion&) = delete;
    LiveMotion& operator=(const LiveMotion&) = delete;

    [[nodiscard]] const StudyScene& Model() const;
    /// Where the components are now.
    [[nodiscard]] std::vector<document::ComponentPlace> Places() const;
    /// Why it had to stop, or nothing.
    [[nodiscard]] std::string Error() const;

    void SetPaused(bool paused);
    void SetGravity(const Vec3& mmPerSecond2);
    void SetCollides(bool collides);
    /// Takes a component by a point of the model. Returns false for one that cannot move.
    bool Grab(const std::string& bodyId, const Vec3& point);
    void PullTo(const Vec3& target);
    void Release();

private:
    struct Impl;
    explicit LiveMotion(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

} // namespace spark3d::motion
