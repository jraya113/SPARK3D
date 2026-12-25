// Faults inside of Open CASCADE that must not end the program.
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/library_faults.hpp"

#include <Standard_Failure.hxx>

#include <gtest/gtest.h>

#include <cstdint>
#include <thread>
#include <vector>

namespace {

using spark3d::kernel::GuardLibrary;

struct Edge {
    int filler[4] = {};
    int number = 7;
};
Edge* volatile gMissing = nullptr;
int gSum = 0;

#if defined(__clang__) || defined(__GNUC__)
__attribute__((no_sanitize("undefined", "address")))
#endif
void UseTheMissingEdge() {
    gSum += const_cast<volatile Edge*>(gMissing)->number;
}

TEST(LibraryFaultTest, ANullPointerIsAnErrorAndNotTheEnd) {
    for (int i = 0; i < 3; ++i) { // It has to work again after the first time.
        EXPECT_THROW(GuardLibrary(UseTheMissingEdge), Standard_Failure);
    }
    std::thread([] { EXPECT_THROW(GuardLibrary(UseTheMissingEdge), Standard_Failure); }).join();
}

TEST(LibraryFaultTest, OtherErrorsAndResultsComeThrough) {
    int made = 0;
    GuardLibrary([&made] { made = 5; });
    EXPECT_EQ(made, 5);
    EXPECT_THROW(GuardLibrary([] { throw 3; }), int);
    EXPECT_THROW(GuardLibrary([] { GuardLibrary(UseTheMissingEdge); }), Standard_Failure);
    // The outer one still works after the inner one is gone.
    EXPECT_THROW(GuardLibrary([] {
                     GuardLibrary([] {});
                     UseTheMissingEdge();
                 }),
                 Standard_Failure);
}

#if defined(__x86_64__) || defined(_M_X64)
// Other processors ignore some bits of an address, so this one can exist there.
#if defined(__clang__) || defined(__GNUC__)
__attribute__((no_sanitize("undefined", "address")))
#endif
void UseAnImpossibleAddress() {
    static volatile std::uintptr_t address = 0x07FFFFFFFFFFFFF8;
    gSum += *reinterpret_cast<const volatile int*>(address);
}

TEST(LibraryFaultTest, AnImpossibleAddressIsAnErrorToo) {
    for (int i = 0; i < 2; ++i) {
        EXPECT_THROW(GuardLibrary(UseAnImpossibleAddress), Standard_Failure);
    }
}
#endif

TEST(LibraryFaultTest, ShellSurvivesWallsThatOpenCascadeCannotJoin) {
    using namespace spark3d::kernel;
    // The hole breaks out through the slanted side just below the top.
    const auto cone = KernelAdapter::MakeCone(35.0, 32.8, 20.0);
    const auto drill = KernelAdapter::MakeCylinder(4.0, 22.0, Axis3{{-25.0, -15.0, -1.0}, {0.0, 0.0, 1.0}});
    const auto body = KernelAdapter::Boolean(cone.value, drill.value, BooleanOp::Cut);
    ASSERT_TRUE(body) << body.error;
    const double volume = KernelAdapter::ComputeVolume(body.value).value;
    for (const std::vector<int>& open : {std::vector<int>{2}, {1, 2}}) {
        for (const double thickness : {-1.0, -2.0}) {
            const auto walls = KernelAdapter::HollowSolid(body.value, open, thickness);
            if (walls) { // Walls inside the body are a part of it.
                EXPECT_LT(KernelAdapter::ComputeVolume(walls.value).value, volume);
            } else {
                EXPECT_FALSE(walls.error.empty());
            }
        }
    }
    // The same body still works for other commands.
    EXPECT_TRUE(KernelAdapter::Validate(body.value).isValid);
}

TEST(LibraryFaultTest, ShellNeedsAFaceThatStaysClosed) {
    using namespace spark3d::kernel;
    const auto ball = KernelAdapter::MakeSphere(20.0);
    ASSERT_TRUE(ball) << ball.error;
    EXPECT_FALSE(KernelAdapter::HollowSolid(ball.value, {0}, -2.0));
    const auto rod = KernelAdapter::MakeCylinder(20.0, 40.0);
    ASSERT_TRUE(rod) << rod.error;
    EXPECT_FALSE(KernelAdapter::HollowSolid(rod.value, {0, 1, 2}, -2.0));
    EXPECT_TRUE(KernelAdapter::HollowSolid(rod.value, {1}, -2.0));
}

#ifndef _WIN32 // GoogleTest catches such a fault itself there.
TEST(LibraryFaultDeathTest, AFaultOutsideStillEndsTheProgram) {
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    GuardLibrary([] {});
    EXPECT_DEATH(UseTheMissingEdge(), "");
}
#endif

} // namespace
