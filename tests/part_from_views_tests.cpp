#include "sketch_model_fixture.hpp"
#include "spark3d/document/part_from_views.hpp"

namespace {

using namespace spark3d;
using namespace spark3d::document;
using namespace spark3d::tests;

/// An L of 60 x 40 x 30 with walls of 10 and a hole of 12 in its foot, in third angle projection:
/// the front below left, the top view above it, and the view from the right beside it.
class PartFromViewsTest : public SketchModelTest {
protected:
    static Drawing Bracket(double up = 50) {
        Drawing d;
        d.Chain({{100, 0}, {160, 0}, {160, 10}, {110, 10}, {110, 30}, {100, 30}}, true); // Front
        d.Rect({100, up}, {160, up + 40});                                                    // Top
        d.Chain({{110, up}, {110, up + 40}}, false);                                          // with the edge of the wall
        d.Circle({140, up + 20}, 6);
        d.Rect({200, 0}, {240, 30}); // Right
        d.Chain({{200, 10}, {240, 10}}, false);
        return d;
    }
    kernel::Result<std::vector<FeatureNode>> Make(const ViewsToPart& wanted, const Drawing& drawing) {
        return PartFromViews(drawing.Data(), wanted, [this](const std::string& id) { return session.GetFeature(id) || session.GetBodyShape(id); });
    }
    static constexpr double kBracket = 60 * 40 * 10 + 10 * 40 * 20 - kPi * 36 * 10;
};

TEST_F(PartFromViewsTest, FindsTheViewsByTheirPlaces) {
    auto views = FindDrawnViews(Bracket().Data(), false);
    ASSERT_EQ(views.size(), 3U);
    EXPECT_EQ(views[0].side, DrawnSide::Front);
    EXPECT_EQ(views[1].side, DrawnSide::Top);
    EXPECT_EQ(views[2].side, DrawnSide::Right);
    views = FindDrawnViews(Bracket(-60).Data(), true); // As in ISO
    ASSERT_EQ(views.size(), 3U);
    EXPECT_EQ(views[0].side, DrawnSide::Top);
    EXPECT_EQ(views[1].side, DrawnSide::Front);
    EXPECT_EQ(views[2].side, DrawnSide::Left);
}

TEST_F(PartFromViewsTest, MakesThePartFromThreeViews) {
    ViewsToPart wanted;
    wanted.views = FindDrawnViews(Bracket().Data(), false);
    const auto made = Make(wanted, Bracket());
    ASSERT_TRUE(made) << made.error;
    ASSERT_EQ(made.value.size(), 4U) << "the view from the right says nothing new";
    const auto result = session.AddFeatures(made.value);
    ASSERT_TRUE(result.ok) << result.error;
    const auto body = made.value[1].outputBodyId;
    EXPECT_NEAR(Volume(body), kBracket, 1e-3);
    const auto box = session.GetBodyBoundingBox(body).value;
    EXPECT_NEAR(box.max.x, 60, 1e-6);
    EXPECT_NEAR(box.max.y, 40, 1e-6);
    EXPECT_NEAR(box.max.z, 30, 1e-6);
    EXPECT_NEAR(box.min.x + box.min.y + box.min.z, 0, 1e-6);

    // A second time, beside the first one
    const auto again = Make(wanted, Bracket());
    ASSERT_TRUE(again);
    EXPECT_TRUE(session.AddFeatures(again.value).ok);

    wanted.inner = InnerLoops::NoneAreHoles;
    const auto solid = Make(wanted, Bracket());
    ASSERT_TRUE(solid) << solid.error;
    EXPECT_EQ(solid.value.size(), 2U) << "without the hole, the front view says it all";
}

TEST_F(PartFromViewsTest, EverySideLooksTheRightWay) {
    // The second view of each part has a cut corner, 10 wide, at its lower left. It must be empty there.
    const auto materialAt = [&](DrawnSide side, double width, double height, Vec3 at) {
        Drawing d;
        d.Rect({0, 0}, {60, 30});
        d.Chain({{110, 0}, {100 + width, 0}, {100 + width, height}, {100, height}, {100, 10}, {110, 10}}, true);
        ViewsToPart wanted;
        wanted.views = FindDrawnViews(d.Data(), false);
        EXPECT_EQ(wanted.views.size(), 2U);
        wanted.views[0].side = DrawnSide::Front;
        wanted.views[1].side = side;
        const auto made = Make(wanted, d);
        EXPECT_TRUE(made) << made.error;
        EXPECT_TRUE(session.AddFeatures(made.value).ok);
        const auto body = session.GetBodyShape(made.value[1].outputBodyId).value;
        EXPECT_NEAR(kernel::KernelAdapter::ComputeVolume(body).value, (width * height - 100) * (72000 / (width * height)), 1e-3);
        const auto probe = kernel::KernelAdapter::MakeBox(5, 5, 5, at).value;
        const auto common = kernel::KernelAdapter::Boolean(body, probe, BooleanOp::Common);
        return common ? kernel::KernelAdapter::ComputeVolume(common.value).value : 0.0;
    };
    EXPECT_NEAR(materialAt(DrawnSide::Top, 60, 40, {0, 0, 10}), 0, 1e-6);
    EXPECT_NEAR(materialAt(DrawnSide::Bottom, 60, 40, {0, 35, 10}), 0, 1e-6);
    EXPECT_NEAR(materialAt(DrawnSide::Right, 40, 30, {30, 0, 0}), 0, 1e-6);
    EXPECT_NEAR(materialAt(DrawnSide::Left, 40, 30, {30, 35, 0}), 0, 1e-6);
}

TEST_F(PartFromViewsTest, SaysWhatDoesNotFit) {
    Drawing d;
    d.Rect({0, 0}, {60, 30});
    ViewsToPart wanted;
    wanted.views = FindDrawnViews(d.Data(), false);
    EXPECT_NE(Make(wanted, d).error.find("depth"), std::string::npos);
    wanted.depth = 25;
    ASSERT_TRUE(Make(wanted, d));
    EXPECT_EQ(Make(wanted, d).value[1].parameters.at(param::kDistance), 25);
    d.Rect({0, 50}, {58, 90});
    wanted.views = FindDrawnViews(d.Data(), false);
    ASSERT_EQ(wanted.views.size(), 2U);
    wanted.views[0].side = DrawnSide::Front;
    wanted.views[1].side = DrawnSide::Top;
    EXPECT_NE(Make(wanted, d).error.find("58.00 mm"), std::string::npos) << Make(wanted, d).error;
}

TEST_F(PartFromViewsTest, AViewOfAnotherSizeIsNotLeftOut) {
    for (const double left : {0.0, 1.0, 2.0}) { // Of the view that is 78 wide, over one of 80
        Drawing d;
        d.Chain({{0, 0}, {80, 0}, {80, 8}, {8, 8}, {8, 40}, {0, 40}}, true);
        d.Rect({left, 60}, {left + 78, 100});
        d.Circle({left + 50, 80}, 5);
        ViewsToPart wanted;
        wanted.views = FindDrawnViews(d.Data(), false);
        ASSERT_EQ(wanted.views.size(), 2U);
        const auto made = Make(wanted, d);
        EXPECT_FALSE(made) << left;
        EXPECT_NE(made.error.find("80.00 mm"), std::string::npos) << made.error;
        EXPECT_NE(made.error.find("78.00 mm"), std::string::npos) << made.error;
    }
    // Something small beside the front view, such as a detail, is no view of the whole part.
    Drawing d;
    d.Rect({0, 0}, {80, 40});
    d.Rect({10, 60}, {30, 80});
    const auto views = FindDrawnViews(d.Data(), false);
    ASSERT_EQ(views.size(), 2U);
    EXPECT_EQ(views[1].side, DrawnSide::None);
}

TEST_F(PartFromViewsTest, FindsTheBorderOfASheet) {
    EXPECT_FALSE(HasSheetBorder(Bracket().Data()));
    auto sheet = Bracket();
    sheet.Rect({80, -20}, {300, 130});
    sheet.Chain({{220, -20}, {220, 0}, {300, 0}}, false); // Title block
    EXPECT_TRUE(HasSheetBorder(sheet.Data()));
    sheet.Rect({230, -20}, {300, 10}); // Another one, which draws over a part of the border
    EXPECT_TRUE(HasSheetBorder(sheet.Data()));

    Drawing plate; // With holes and one pocket
    plate.Rect({0, 0}, {100, 60});
    plate.Circle({10, 10}, 3).Circle({90, 10}, 3).Circle({90, 50}, 3).Circle({10, 50}, 3);
    plate.Rect({40, 20}, {60, 40});
    EXPECT_FALSE(HasSheetBorder(plate.Data()));
}

} // namespace
