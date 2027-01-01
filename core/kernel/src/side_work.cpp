#include "side_work.hpp"

#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <thread>

namespace spark3d::kernel::detail {

namespace {

std::atomic<int> gLeftBehind{0};

/// A step that still runs would use what the end of the program takes apart, so the program then ends at once.
void EndWithoutThem() {
    if (gLeftBehind > 0) {
        std::fflush(nullptr);
        std::_Exit(EXIT_SUCCESS);
    }
}

struct Progress {
    std::mutex mutex;
    std::condition_variable changed;
    bool isDone = false;
    bool isLeftBehind = false;
};

} // namespace

bool EndsInTime(std::function<void()> work, std::chrono::milliseconds time) {
    const auto progress = std::make_shared<Progress>();
    std::thread thread([progress, work = std::move(work)]() mutable {
        work();
        work = nullptr; // Lets go of everything before anyone goes on.
        const std::lock_guard lock(progress->mutex);
        progress->isDone = true;
        if (progress->isLeftBehind) {
            --gLeftBehind;
        }
        progress->changed.notify_all();
    });
    {
        std::unique_lock lock(progress->mutex);
        if (!progress->changed.wait_for(lock, time, [&] { return progress->isDone; })) {
            progress->isLeftBehind = true;
            ++gLeftBehind;
        }
    }
    if (!progress->isLeftBehind) {
        thread.join();
        return true;
    }
    static std::once_flag once;
    std::call_once(once, [] { std::atexit(&EndWithoutThem); });
    thread.detach();
    return false;
}

int StepsLeftBehind() {
    return gLeftBehind;
}

} // namespace spark3d::kernel::detail
