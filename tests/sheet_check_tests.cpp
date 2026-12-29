#include "spark3d/sheetmetal/sheet_check.hpp"

#include <gtest/gtest.h>

using namespace spark3d::sheetmetal;
using spark3d::kernel::ProfileCurve;
using spark3d::kernel::SketchCurveKind;
using spark3d::kernel::Vec2;

namespace {

/// 100 x 50 x 2 mm with a bend across its middle, 4 mm wide in the flat sheet.
FlatPattern BentPlate() {
    FlatPattern plate;
    plate.thicknessMm = 2.0;
    const Vec2 corners[] = {{0, 0}, {100, 0}, {100, 50}, {0, 50}};
    for (int i = 0; i < 4; ++i) {
        plate.outline.push_back({SketchCurveKind::Line, {corners[i], corners[(i + 1) % 4]}});
    }
    FlatBend bend;
    bend.id = "Flange 1";
    bend.radiusMm = 2.0;
    bend.bendAllowanceMm = 4.0;
    bend.lines = {{{50, 0}, {50, 50}}};
    plate.bends.push_back(bend);
    return plate;
}

ProfileCurve Hole(double u, double radius) {
    return {SketchCurveKind::Circle, {{u, 25}}, radius};
}

} // namespace

TEST(SheetCheckTest, APlainSheetHasNoConcerns) {
    auto plate = BentPlate();
    plate.outline.push_back(Hole(20, 5));
    EXPECT_TRUE(CheckFlatSheet(plate).empty());
    EXPECT_TRUE(CheckFlatSheet({}).empty());
}

TEST(SheetCheckTest, ATightBendIsNamedAndAHemIsNot) {
    auto plate = BentPlate();
    plate.bends[0].radiusMm = 0.5;
    const auto found = CheckFlatSheet(plate);
    ASSERT_EQ(found.size(), 1u);
    EXPECT_EQ(found[0].kind, SheetConcern::Kind::TightBend);
    EXPECT_DOUBLE_EQ(found[0].isMm, 0.5);
    EXPECT_DOUBLE_EQ(found[0].leastMm, 2.0);
    plate.bends[0].angleDeg = 180.0;
    EXPECT_TRUE(CheckFlatSheet(plate).empty());
}

TEST(SheetCheckTest, HolesNeedTwiceTheThicknessBesideTheBend) {
    auto plate = BentPlate();
    plate.outline.push_back(Hole(39, 5)); // Ends 6 mm from the middle of the bend: 2 mm of it and twice 2 mm
    EXPECT_TRUE(CheckFlatSheet(plate).empty());
    plate.outline.back() = Hole(40, 5);
    const auto found = CheckFlatSheet(plate);
    ASSERT_EQ(found.size(), 1u);
    EXPECT_EQ(found[0].kind, SheetConcern::Kind::HoleNearBend);
    EXPECT_EQ(found[0].bend, 0);
    EXPECT_NEAR(found[0].isMm, 5.0, 0.02);
    EXPECT_DOUBLE_EQ(found[0].leastMm, 6.0);
    EXPECT_NEAR(found[0].at.u, 45.0, 0.05);
}

TEST(SheetCheckTest, AHoleOfSeveralCurvesCountsOnce) {
    auto plate = BentPlate();
    // The curves of a hole can come in any order and direction.
    plate.outline.push_back({SketchCurveKind::Line, {{42, 10}, {48, 10}}});
    plate.outline.push_back({SketchCurveKind::Line, {{42, 20}, {42, 10}}});
    plate.outline.push_back({SketchCurveKind::Line, {{42, 20}, {48, 20}}});
    plate.outline.push_back({SketchCurveKind::Line, {{48, 10}, {48, 20}}});
    const auto found = CheckFlatSheet(plate);
    ASSERT_EQ(found.size(), 1u);
    EXPECT_NEAR(found[0].isMm, 2.0, 1.0e-9);
}
