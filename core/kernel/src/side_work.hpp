#pragma once

#include <chrono>
#include <exception>
#include <functional>
#include <memory>
#include <optional>
#include <utility>

namespace spark3d::kernel::detail {

/// Private to core/kernel: runs `work` on a thread of its own and waits for it. False when it takes longer than `time`.
/// Nothing can stop a single step of Open CASCADE, so the work then goes on by itself until it ends, and nobody looks
/// at it any more. Everything that it uses must belong to it.
[[nodiscard]] bool EndsInTime(std::function<void()> work, std::chrono::milliseconds time);

/// How many steps that took too long are still running.
[[nodiscard]] int StepsLeftBehind();

/// What `work` returns, or nothing when it takes too long. Passes on what it throws.
template <typename Value>
[[nodiscard]] std::optional<Value> ResultInTime(std::function<Value()> work, std::chrono::milliseconds time) {
    struct Outcome {
        std::optional<Value> value;
        std::exception_ptr error;
    };
    const auto outcome = std::make_shared<Outcome>();
    const bool isDone = EndsInTime(
        [outcome, work = std::move(work)]() {
            try {
                outcome->value = work();
            } catch (...) {
                outcome->error = std::current_exception();
            }
        },
        time);
    if (!isDone) {
        return std::nullopt;
    }
    if (outcome->error) {
        std::rethrow_exception(outcome->error);
    }
    return std::move(outcome->value);
}

} // namespace spark3d::kernel::detail
