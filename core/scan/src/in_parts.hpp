#pragma once

#include <algorithm>
#include <cstddef>
#include <thread>
#include <vector>

namespace spark3d::scan {

/// Divides 0 to `count` among the cores. `work` gets the first number of its part and the one after the last.
template <class Work>
void InParts(std::size_t count, const Work& work) {
    const std::size_t parts = std::clamp<std::size_t>(std::thread::hardware_concurrency(), 1, 16);
    std::vector<std::thread> threads;
    for (std::size_t part = 0; part < parts; ++part) {
        threads.emplace_back([&work, first = count * part / parts, last = count * (part + 1) / parts]() { work(first, last); });
    }
    for (auto& thread : threads) {
        thread.join();
    }
}

} // namespace spark3d::scan
