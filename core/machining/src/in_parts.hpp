#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <thread>
#include <vector>

namespace spark3d::machining {

/// Calls `work` with each number from 0 to `count`, on all cores.
template <class Work>
void ForEach(std::size_t count, const Work& work) {
    std::atomic<std::size_t> next{0};
    const auto run = [&]() {
        for (std::size_t i = next++; i < count; i = next++) {
            work(i);
        }
    };
    const std::size_t cores = std::clamp<std::size_t>(std::thread::hardware_concurrency(), 1, 16);
    std::vector<std::thread> threads;
    for (std::size_t i = 1; i < std::min(cores, count); ++i) {
        threads.emplace_back(run);
    }
    run();
    for (auto& thread : threads) {
        thread.join();
    }
}

} // namespace spark3d::machining
