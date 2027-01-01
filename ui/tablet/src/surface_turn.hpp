#pragma once

#include <atomic>
#include <chrono>
#include <functional>

namespace spark3d::ui::tablet {

/// Keeps one thread still while another one takes a lock. The two threads share the object.
///
/// Android's own thread calls `Hold`. As long as that runs, no screen reader can ask Qt for what is on the screen,
/// which would take the lock. Qt's thread calls `WaitUntilHeld`, and then makes the surface of a window.
class SurfaceTurn {
public:
    /// Returns when `isTaken` is true, when `End` was called, or after `limit`.
    void Hold(const std::function<bool()>& isTaken, std::chrono::milliseconds limit);
    /// Calls `answer` again and again until the other thread is held, because that one may wait for an answer first.
    /// Returns false when it was not held within `limit`. It is never held after that.
    [[nodiscard]] bool WaitUntilHeld(const std::function<void()>& answer, std::chrono::milliseconds limit);
    void End() { isOver_ = true; }

private:
    std::atomic<bool> isHeld_{false};
    std::atomic<bool> isOver_{false};
};

} // namespace spark3d::ui::tablet
