#pragma once

#include <OSD_Parallel.hxx>

#include <algorithm>
#include <cstddef>

namespace spark3d::simulation {

/// Calls use(i) for each number below `count`, in several threads. Each takes `kBlock` numbers at a time.
template <std::size_t kBlock = 1024, typename Use>
void ForAll(std::size_t count, const Use& use) {
    const auto blocks = static_cast<int>((count + kBlock - 1) / kBlock);
    OSD_Parallel::For(0, blocks, [&use, count](int block) {
        const std::size_t start = static_cast<std::size_t>(block) * kBlock;
        for (std::size_t i = start; i < std::min(count, start + kBlock); ++i) {
            use(i);
        }
    });
}

} // namespace spark3d::simulation
