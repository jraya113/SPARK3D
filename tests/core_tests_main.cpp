#include "spark3d/kernel/program_end.hpp"

#include <gtest/gtest.h>

int main(int argc, char** argv) {
    ::testing::InitGoogleTest(&argc, argv);
    return spark3d::kernel::EndProgram(RUN_ALL_TESTS());
}
