#pragma once

#include <functional>
#include <mutex>

namespace spark3d::drawing::detail {

/// Runs jobs one after another on a thread of its own, for all models together.
void RunLater(std::function<void()> job);

/// Hold this while working out a view. The search for hidden lines is not meant to run twice at once.
[[nodiscard]] std::mutex& Computing();

} // namespace spark3d::drawing::detail
