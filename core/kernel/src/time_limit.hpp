#pragma once

#include <Message_ProgressIndicator.hxx>
#include <Message_ProgressRange.hxx>

#include <chrono>

namespace spark3d::kernel::detail {

/// Private to core/kernel: stops steps of Open CASCADE that take too long. They then end without a result.
class TimeLimit : public Message_ProgressIndicator {
public:
    using Clock = std::chrono::steady_clock;

    explicit TimeLimit(Clock::time_point end) : end_(end) {}
    explicit TimeLimit(std::chrono::seconds time) : end_(Clock::now() + time) {}

    [[nodiscard]] bool IsOver() const { return Clock::now() > end_; }
    bool UserBreak() override { return IsOver(); }

    /// What a step gets to know about the limit.
    [[nodiscard]] Message_ProgressRange Range() { return Start(); }

protected:
    void Show(const Message_ProgressScope&, const bool) override {}

private:
    Clock::time_point end_;
};

} // namespace spark3d::kernel::detail
