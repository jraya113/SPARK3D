// Steps of the library that nothing can stop, and that nobody waits for any more.
#include "side_work.hpp"

#include "spark3d/kernel/program_end.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <cstdlib>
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

TEST(SideWork, TheProgramKeepsItsCodeWithoutAStep) {
    EXPECT_EQ(spark3d::kernel::EndProgram(0), 0);
    EXPECT_EQ(spark3d::kernel::EndProgram(3), 3);
}

#if GTEST_HAS_DEATH_TEST
namespace {

void LeaveAStepBehind() {
    static_cast<void>(EndsInTime([] { std::this_thread::sleep_for(60s); }, 20ms));
}

} // namespace

TEST(SideWorkDeathTest, AProgramWithAStepLeftBehindKeepsItsCode) {
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    const auto endWith = [](int code) {
        LeaveAStepBehind();
        static_cast<void>(spark3d::kernel::EndProgram(code));
        std::abort(); // It should have ended above.
    };
    EXPECT_EXIT(endWith(3), ::testing::ExitedWithCode(3), "");
    EXPECT_EXIT(endWith(0), ::testing::ExitedWithCode(0), "");
}

TEST(SideWorkDeathTest, AProgramThatForgetsTheStepReportsAFailure) {
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    const auto endNormally = [] {
        LeaveAStepBehind();
        std::exit(EXIT_SUCCESS);
    };
    EXPECT_EXIT(endNormally(), ::testing::ExitedWithCode(EXIT_FAILURE), "");
}
#endif
