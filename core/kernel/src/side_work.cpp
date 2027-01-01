#include "side_work.hpp"

#include "spark3d/kernel/program_end.hpp"

#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <mutex>
#include <thread>

namespace spark3d::kernel::detail {

namespace {

std::atomic<int> gLeftBehind{0};

/// For programs without EndProgram. Nobody knows their exit code here, so this must not claim a success.
void EndWithoutThem() {
    static_cast<void>(EndProgram(EXIT_FAILURE));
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

int spark3d::kernel::EndProgram(int code) {
    if (detail::StepsLeftBehind() > 0) {
        std::cout.flush();
        std::fflush(nullptr);
        std::_Exit(code);
    }
    return code;
}
