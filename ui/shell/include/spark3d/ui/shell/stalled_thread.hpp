#pragma once

#include <chrono>

namespace spark3d::ui::shell {

/// Tells a thread that waits for something from a thread that works.
///
/// Another thread looks at it at regular times. Before each look it posts a request to the event
/// loop of the watched thread. A thread that works for a long time doesn't answer either, but it
/// uses processor time. A thread that is idle answers. Only a thread that waits does neither.
class StalledThread {
public:
    /// `looksNeeded` looks in a row without an answer and without work make a stalled thread.
    explicit StalledThread(int looksNeeded = 2) noexcept
        : needed_(looksNeeded) {}

    /// One look. `answered` is whether the thread ran the request that was posted at the look
    /// before. `used` is the processor time that the thread has used since it began.
    /// Returns true when the thread is stalled. After that it counts from zero again, so a thread
    /// that stays stalled is reported once every `looksNeeded` looks.
    [[nodiscard]] bool Look(bool answered, std::chrono::nanoseconds used) noexcept {
        const bool worked = !known_ || used - last_ >= kWork;
        known_ = true;
        last_ = used;
        still_ = answered || worked ? 0 : still_ + 1;
        if (still_ < needed_) {
            return false;
        }
        still_ = 0;
        return true;
    }

    /// Forgets the looks so far, for example after a time without looks.
    void Reset() noexcept {
        known_ = false;
        still_ = 0;
    }

private:
    /// Less than this between two looks is the cost of waiting itself.
    static constexpr std::chrono::milliseconds kWork{1};

    int needed_;
    int still_ = 0;
    bool known_ = false;
    std::chrono::nanoseconds last_{0};
};

} // namespace spark3d::ui::shell
