#include "cadir_part.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/imported_body.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/recognition/design_history.hpp"

#include <gtest/gtest.h>

#include <atomic>
#include <string>
#include <utility>
#include <vector>

using namespace spark3d;
using document::DocumentSession;
using document::FeatureType;
using kernel::KernelAdapter;
using kernel::Shape;
using recognition::RebuildHistory;
using tests::CadirPart;
namespace param = document::param;

namespace {

/// 60 x 40 x 10 with a hole of 8 mm through its middle.
Shape Plate() {
    kernel::HoleSpec hole;
    hole.axis = {{30, 20, 10}, {0, 0, -1}};
    hole.diameter = 8.0;
    hole.throughAll = true;
    return KernelAdapter::MakeHole(KernelAdapter::MakeBox(60, 40, 10).value, hole).value;
}

CadirPart PlateSteps() {
    CadirPart part;
    const auto outline = part.Sketch(0);
    part.Rectangle(outline, 0, 0, 60, 40);
    part.Extrude("Base", outline, "new", CadirPart::Amount(10));
    return part;
}

void AddHole(CadirPart& part, double diameter = 8.0) {
    const auto center = part.Sketch(10);
    part.Point(center, 30, 20);
    part.Hole("Bore", center, diameter, {{"kind", "through_all"}});
}

std::vector<FeatureType> Types(const std::vector<document::FeatureNode>& features) {
    std::vector<FeatureType> out;
    for (const auto& f : features) {
        out.push_back(f.type);
    }
    return out;
}

} // namespace

TEST(DesignHistoryTest, StepsBecomeFeaturesThatCanBeChanged) {
    auto part = PlateSteps();
    AddHole(part);
    const auto history = RebuildHistory(part.Text(), Plate());
    ASSERT_TRUE(history) << history.error;
    EXPECT_TRUE(history.value.complete) << history.value.problemStep << ": " << history.value.problem;
    EXPECT_EQ(history.value.steps, 2);
    EXPECT_EQ(history.value.rebuilt, 2);
    EXPECT_EQ(Types(history.value.features), (std::vector{FeatureType::Sketch, FeatureType::ExtrudeSketch, FeatureType::Sketch, FeatureType::Hole}));
    EXPECT_EQ(history.value.features[1].name, "Base");
    EXPECT_EQ(history.value.features[3].name, "Bore");

    DocumentSession session;
    ASSERT_TRUE(session.LoadState(document::DocumentWithSteps(history.value.features)).ok);
    ASSERT_EQ(session.ListBodies().size(), 1u);
    ASSERT_TRUE(session.SetParameter(history.value.features[1].id, param::kDistance, 20.0).ok);
    ASSERT_TRUE(session.SetParameter(history.value.features[3].id, param::kDiameter, 4.0).ok);
    EXPECT_NEAR(session.GetBodyVolume(session.ListBodies().front().id).value, 60.0 * 40.0 * 20.0 - 3.14159265 * 4.0 * 20.0, 0.01);
    // The next feature gets a number of its own.
    EXPECT_EQ(session.NextFeatureNumber(), 5);
}

TEST(DesignHistoryTest, AScrewSizeMakesATappedHole) {
    kernel::HoleSpec hole;
    hole.axis = {{30, 20, 10}, {0, 0, -1}};
    hole.diameter = 3.3;
    hole.throughAll = true;
    const auto original = KernelAdapter::MakeHole(KernelAdapter::MakeBox(60, 40, 10).value, hole);
    ASSERT_TRUE(original) << original.error;

    // The size is read only when it fits the drill. A word after the size does no harm.
    for (const auto& [size, isTapped] : {std::pair("M4x0.7", true), std::pair("M4x0.7 - 6H", true), std::pair("M8x1.25", false)}) {
        auto part = PlateSteps();
        const auto center = part.Sketch(10);
        part.Point(center, 30, 20);
        part.Hole("Thread", center, 3.3, {{"kind", "through_all"}})["definition"]["operation"]["value"]["thread"]["standard"]["size"] = {{"kind", "literal"}, {"value", size}};
        const auto history = RebuildHistory(part.Text(), original.value);
        ASSERT_TRUE(history) << history.error;
        ASSERT_EQ(history.value.features.size(), 4u) << size;
        const auto& values = history.value.features[3].parameters;
        EXPECT_EQ(values.contains(param::kTapped), isTapped) << size;
        EXPECT_NEAR(values.at(param::kDiameter), isTapped ? 4.0 : 3.3, 1.0e-9) << size;
        if (isTapped) {
            EXPECT_NEAR(values.at(param::kPitch), 0.7, 1.0e-9) << size;
        }
    }
}

TEST(DesignHistoryTest, StepsGetTheIdsThatAreAskedFor) {
    recognition::RecognitionOptions options;
    options.firstFeatureNumber = 7;
    options.bodyId = "body_3";
    const auto history = RebuildHistory(PlateSteps().Text(), KernelAdapter::MakeBox(60, 40, 10).value, options);
    ASSERT_TRUE(history) << history.error;
    ASSERT_TRUE(history.value.complete);
    EXPECT_EQ(history.value.features.front().id, "feat_7");
    EXPECT_EQ(document::BodiesMadeBy(history.value.features), std::vector<std::string>{"body_3"});
}

TEST(DesignHistoryTest, RoundsTheEdgesThatTheFileNames) {
    auto part = PlateSteps();
    part.Fillet("Corner", 5.0, CadirPart::Json::array({CadirPart::PickEdge(CadirPart::Xyz(60, 40, 0), CadirPart::Xyz(60, 40, 10))}));
    const auto box = KernelAdapter::MakeBox(60, 40, 10).value;
    int corner = -1;
    const auto edges = KernelAdapter::EnumerateEdges(box);
    for (std::size_t i = 0; i < edges.size(); ++i) {
        if (edges[i].start.x == 60.0 && edges[i].start.y == 40.0 && edges[i].end.x == 60.0 && edges[i].end.y == 40.0) {
            corner = static_cast<int>(i);
        }
    }
    ASSERT_GE(corner, 0);
    const auto history = RebuildHistory(part.Text(), KernelAdapter::FilletEdges(box, std::vector<int>{corner}, 5.0).value);
    ASSERT_TRUE(history) << history.error;
    EXPECT_TRUE(history.value.complete) << history.value.problem;
    EXPECT_EQ(history.value.features.back().type, FeatureType::Fillet);
    EXPECT_EQ(history.value.features.back().targetEdgeIds.size(), 1u);
}

TEST(DesignHistoryTest, FindsALengthThatTheFileDoesNotSay) {
    CadirPart part;
    const auto outline = part.Sketch(0);
    part.Rectangle(outline, 0, 0, 60, 40);
    part.Extrude("Base", outline, "new", {{"kind", "unread"}});
    const auto history = RebuildHistory(part.Text(), KernelAdapter::MakeBox(60, 40, 12.5).value);
    ASSERT_TRUE(history) << history.error;
    EXPECT_TRUE(history.value.complete) << history.value.problem;
}

TEST(DesignHistoryTest, StepsThatAreSwitchedOffAreLeftOut) {
    auto part = PlateSteps();
    const auto center = part.Sketch(10);
    part.Point(center, 30, 20);
    part.Hole("Off", center, 8.0, {{"kind", "through_all"}})["suppressed"]["value"] = true;
    const auto history = RebuildHistory(part.Text(), KernelAdapter::MakeBox(60, 40, 10).value);
    ASSERT_TRUE(history) << history.error;
    EXPECT_TRUE(history.value.complete) << history.value.problem;
    EXPECT_EQ(history.value.steps, 1);
    EXPECT_EQ(history.value.suppressed, 1);
}

TEST(DesignHistoryTest, HolesThatChangeNothingAreLeftOut) {
    auto part = PlateSteps();
    AddHole(part);
    const auto beside = part.Sketch(10);
    part.Point(beside, 100, 20);
    part.Hole("Beside", beside, 5.0, {{"kind", "through_all"}});
    const auto history = RebuildHistory(part.Text(), Plate());
    ASSERT_TRUE(history) << history.error;
    EXPECT_TRUE(history.value.complete) << history.value.problemStep << ": " << history.value.problem;
    EXPECT_EQ(history.value.steps, 2);
    EXPECT_EQ(history.value.suppressed, 1);
}

TEST(DesignHistoryTest, FindsTheDepthOfAHoleInTheSide) {
    auto part = PlateSteps();
    const auto side = part.Sketch(CadirPart::Xyz(0, 0, 0), CadirPart::Xyz(1, 0, 0), CadirPart::Xyz(0, 0, 1), CadirPart::Xyz(0, -1, 0));
    part.Point(side, 20, 5);
    part.Hole("Side", side, 6.0, {{"kind", "unread"}});
    kernel::HoleSpec hole;
    hole.axis = {{20, 0, 5}, {0, 1, 0}};
    hole.diameter = 6.0;
    hole.depth = 15.0;
    const auto original = KernelAdapter::MakeHole(KernelAdapter::MakeBox(60, 40, 10).value, hole);
    ASSERT_TRUE(original) << original.error;
    const auto history = RebuildHistory(part.Text(), original.value);
    ASSERT_TRUE(history) << history.error;
    EXPECT_TRUE(history.value.complete) << history.value.problemStep << ": " << history.value.problem;
    EXPECT_NEAR(history.value.features.back().parameters.at(param::kDepth), 15.0, 1.0e-6);
}

TEST(DesignHistoryTest, ClosesTinyGapsInAnOutline) {
    CadirPart part;
    const auto outline = part.Sketch(0);
    part.Line(outline, 0, 0, 60, 0);
    part.Line(outline, 60, 0, 60, 40);
    part.Line(outline, 60, 40.00004, 0, 40);
    part.Line(outline, 0, 40, 0.00004, 0);
    part.Extrude("Base", outline, "new", CadirPart::Amount(10));
    const auto history = RebuildHistory(part.Text(), KernelAdapter::MakeBox(60, 40, 10).value);
    ASSERT_TRUE(history) << history.error;
    EXPECT_TRUE(history.value.complete) << history.value.problemStep << ": " << history.value.problem;
}

TEST(DesignHistoryTest, NamesTheStepThatItCannotRebuild) {
    auto part = PlateSteps();
    part.Step("Emboss 1", "emboss", CadirPart::Json::object());
    AddHole(part);
    const auto history = RebuildHistory(part.Text(), Plate());
    ASSERT_TRUE(history) << history.error;
    EXPECT_FALSE(history.value.complete);
    EXPECT_EQ(history.value.steps, 3);
    EXPECT_EQ(history.value.rebuilt, 1);
    EXPECT_EQ(history.value.problemStep, "Emboss 1");
    EXPECT_FALSE(history.value.problem.empty());
}

TEST(DesignHistoryTest, AnotherShapeIsNeverCalledComplete) {
    auto part = PlateSteps();
    AddHole(part, 9.0); // The file says 8 mm in its shape.
    const auto history = RebuildHistory(part.Text(), Plate());
    ASSERT_TRUE(history) << history.error;
    EXPECT_FALSE(history.value.complete);
    EXPECT_TRUE(history.value.problemStep.empty());
    EXPECT_FALSE(history.value.problem.empty());
}

TEST(DesignHistoryTest, RefusesWhatIsNoHistory) {
    const auto box = KernelAdapter::MakeBox(60, 40, 10).value;
    EXPECT_FALSE(RebuildHistory("", box));
    EXPECT_FALSE(RebuildHistory("{\"design\": [1, 2", box));
    EXPECT_FALSE(RebuildHistory("[]", box));
    EXPECT_FALSE(RebuildHistory("{\"design\": {\"features\": 5, \"containers\": \"x\"}}", box));
    const std::atomic<bool> cancelled = true;
    recognition::RecognitionOptions options;
    options.cancelled = &cancelled;
    EXPECT_FALSE(RebuildHistory(PlateSteps().Text(), box, options));
}

TEST(DesignHistoryTest, NumbersOfFeatures) {
    EXPECT_EQ(document::NumberOfFeature("feat_12"), 12);
    EXPECT_EQ(document::NumberOfFeature("feat_"), 0);
    EXPECT_EQ(document::NumberOfFeature("feat_1x"), 0);
    EXPECT_EQ(document::NumberOfFeature("body_1"), 0);
}
