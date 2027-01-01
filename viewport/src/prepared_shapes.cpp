#include "spark3d/viewport/prepared_shapes.hpp"

#include "display_shape.hpp"
#include "shared_looks.hpp"

#include <algorithm>
#include <cstddef>
#include <memory>
#include <mutex>
#include <utility>

namespace spark3d::viewport {

namespace {

constexpr std::size_t kMost = 6;

struct Prepared {
    std::mutex busy;
    std::vector<std::shared_ptr<const SharedLook>> looks; // The last one first
};

Prepared& Known() {
    static Prepared known;
    return known;
}

} // namespace

std::shared_ptr<const SharedLook> PreparedLook(const kernel::Shape& part) {
    auto& known = Known();
    const std::scoped_lock lock(known.busy);
    const auto at = std::ranges::find_if(known.looks, [&](const auto& look) { return look->original.Impl() == part.Impl(); });
    return at == known.looks.end() ? nullptr : *at;
}

void PrepareParts(const std::vector<kernel::Shape>& parts) {
    EnsureMesher();
    for (const auto& part : parts) {
        if (part.IsNull() || PreparedLook(part)) {
            continue;
        }
        if (auto look = MakeLook(part, {})) {
            auto& known = Known();
            const std::scoped_lock lock(known.busy);
            known.looks.insert(known.looks.begin(), std::move(look));
            known.looks.resize(std::min(known.looks.size(), kMost));
        }
    }
}

} // namespace spark3d::viewport
