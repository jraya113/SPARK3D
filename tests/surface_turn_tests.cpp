#include "surface_turn.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <chrono>
#include <thread>

using namespace std::chrono_literals;
using spark3d::ui::tablet::SurfaceTurn;

namespace {

double SecondsSince(std::chrono::steady_clock::time_point start) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
}

} // namespace

TEST(SurfaceTurnTest, TheOtherThreadIsHeldUntilTheLockIsTaken) {
    SurfaceTurn turn;
    std::atomic<bool> isTaken{false};
    std::atomic<bool> isReleased{false};
    std::thread other([&]() {
        turn.Hold([&]() { return isTaken.load(); }, 20s);
        isReleased = true;
    });
    EXPECT_TRUE(turn.WaitUntilHeld([]() {}, 20s));
    std::this_thread::sleep_for(50ms);
    EXPECT_FALSE(isReleased);
    isTaken = true;
    other.join(); // Would last 20 s otherwise
    EXPECT_TRUE(isReleased);
}

// Android's thread waits for the answer to its question before it can do anything else.
TEST(SurfaceTurnTest, AQuestionFromBeforeIsAnsweredFirst) {
    SurfaceTurn turn;
    std::atomic<bool> isAnswered{false};
    std::thread other([&]() {
        while (!isAnswered) {
            std::this_thread::sleep_for(1ms);
        }
        turn.Hold([]() { return false; }, 20s);
    });
    EXPECT_TRUE(turn.WaitUntilHeld([&]() { isAnswered = true; }, 20s));
    turn.End();
    other.join();
}

TEST(SurfaceTurnTest, NothingIsHeldForLong) {
    SurfaceTurn late;
    EXPECT_FALSE(late.WaitUntilHeld([]() {}, 20ms));
    auto start = std::chrono::steady_clock::now();
    late.Hold([]() { return false; }, 20s); // Comes after the other thread gave up
    EXPECT_LT(SecondsSince(start), 10.0);

    SurfaceTurn unused;
    start = std::chrono::steady_clock::now();
    unused.Hold([]() { return false; }, 30ms);
    EXPECT_GE(SecondsSince(start), 0.03);
}
