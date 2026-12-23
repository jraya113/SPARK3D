// Faults inside of Open CASCADE that must not end the program.
#include "spark3d/kernel/library_faults.hpp"

#include <Standard_Failure.hxx>

#include <gtest/gtest.h>

#include <thread>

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

#ifndef _WIN32 // GoogleTest catches such a fault itself there.
TEST(LibraryFaultDeathTest, AFaultOutsideStillEndsTheProgram) {
    GTEST_FLAG_SET(death_test_style, "threadsafe");
    GuardLibrary([] {});
    EXPECT_DEATH(UseTheMissingEdge(), "");
}
#endif

} // namespace
