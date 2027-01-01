#include "surface_turn.hpp"

#include <thread>

namespace spark3d::ui::tablet {

using Clock = std::chrono::steady_clock;

void SurfaceTurn::Hold(const std::function<bool()>& isTaken, std::chrono::milliseconds limit) {
    // To look at the lock is to take it for an instant, so this doesn't look more often than needed.
    constexpr std::chrono::milliseconds kBetweenLooks{5};
    const auto end = Clock::now() + limit;
    isHeld_ = true;
    while (!isOver_ && Clock::now() < end && !isTaken()) {
        std::this_thread::sleep_for(kBetweenLooks);
    }
}

bool SurfaceTurn::WaitUntilHeld(const std::function<void()>& answer, std::chrono::milliseconds limit) {
    constexpr std::chrono::milliseconds kBetweenAnswers{1};
    const auto end = Clock::now() + limit;
    while (!isHeld_) {
        if (Clock::now() >= end) {
            End();
            return false;
        }
        answer();
        std::this_thread::sleep_for(kBetweenAnswers);
    }
    return true;
}

} // namespace spark3d::ui::tablet
