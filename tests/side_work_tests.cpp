// Steps of the library that nothing can stop, and that nobody waits for any more.
#include "side_work.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <future>
#include <memory>
#include <stdexcept>
#include <thread>

using namespace std::chrono_literals;
using spark3d::kernel::detail::EndsInTime;
using spark3d::kernel::detail::ResultInTime;
using spark3d::kernel::detail::StepsLeftBehind;

TEST(SideWork, PassesOnWhatItGetsInTime) {
    EXPECT_EQ(ResultInTime<int>([] { return 7; }, 60s), 7);
    EXPECT_THROW(static_cast<void>(ResultInTime<int>([]() -> int { throw std::runtime_error("no"); }, 60s)), std::runtime_error);
    EXPECT_EQ(StepsLeftBehind(), 0);
}

TEST(SideWork, GoesOnWithoutAStepThatTakesTooLong) {
    auto release = std::make_shared<std::promise<void>>();
    const auto isUsed = std::make_shared<std::atomic<bool>>(false);
    EXPECT_FALSE(EndsInTime([done = release->get_future().share(), isUsed] {
        done.wait();
        *isUsed = true;
    },
                            20ms));
    EXPECT_EQ(StepsLeftBehind(), 1);
    release->set_value();
    for (int i = 0; i < 500 && StepsLeftBehind() > 0; ++i) {
        std::this_thread::sleep_for(10ms);
    }
    EXPECT_TRUE(*isUsed);
    EXPECT_EQ(StepsLeftBehind(), 0) << "it has ended by itself";
}
