// Tables that change the size and twist of a sweep.
#include "spark3d/kernel/sweep_law.hpp"

#include <gtest/gtest.h>

#include <limits>

using namespace spark3d::kernel;

TEST(SweepLawTest, GoesThroughItsRows) {
    SweepLaw law{{{0.0, 1.0, 0.0}, {0.3, 2.0, 90.0}, {0.6, 2.0, 90.0}, {1.0, 0.5, 360.0}}};
    for (const bool straight : {false, true}) {
        law.straight = straight;
        for (const auto& row : law.points) {
            EXPECT_NEAR(LawAt(law, row.at).scale, row.scale, 1e-12);
            EXPECT_NEAR(LawAt(law, row.at).twistDegrees, row.twistDegrees, 1e-9);
        }
        double last = -1.0;
        for (int i = 0; i <= 100; ++i) {
            const auto now = LawAt(law, 0.01 * i);
            EXPECT_LE(now.scale, 2.0 + 1e-12) << "no bump between the rows";
            EXPECT_GE(now.scale, 0.5 - 1e-12);
            EXPECT_GE(now.twistDegrees, last - 1e-9) << "it never turns back";
            last = now.twistDegrees;
        }
    }
    EXPECT_NEAR(LawAt(law, 0.15).scale, 1.5, 1e-12);
    EXPECT_NEAR(LawAt({{{0.2, 3.0, 5.0}, {0.8, 1.0, 0.0}}}, 0.1).scale, 3.0, 1e-12);
    EXPECT_NEAR(LawAt({}, 0.5).scale, 1.0, 1e-12);
}

TEST(SweepLawTest, RefusesBadRows) {
    EXPECT_TRUE(CheckLaw({}).empty());
    EXPECT_TRUE(CheckLaw({{0.0, 1.0, 0.0}, {1.0, 2.0, -720.0}}).empty());
    EXPECT_FALSE(CheckLaw({{0.5, 1.0, 0.0}, {0.5, 2.0, 0.0}}).empty());
    EXPECT_FALSE(CheckLaw({{-0.1, 1.0, 0.0}}).empty());
    EXPECT_FALSE(CheckLaw({{0.0, 0.0, 0.0}}).empty());
    EXPECT_FALSE(CheckLaw({{0.0, std::numeric_limits<double>::quiet_NaN(), 0.0}}).empty());
    EXPECT_FALSE(CheckLaw({{0.0, 1.0, 1.0e9}}).empty());
    EXPECT_FALSE(CheckLaw(std::vector<LawPoint>(1000)).empty());
}
