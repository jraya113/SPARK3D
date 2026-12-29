#include "spark3d/assembly/line_through.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/fastener_stack.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <string>
#include <vector>

namespace {

namespace param = spark3d::document::param;
using spark3d::document::AnalyzeFasteners;
using spark3d::document::ComponentLibrary;
using spark3d::document::DocumentSession;
using spark3d::document::FastenerStack;
using spark3d::document::FeatureNode;
using spark3d::document::FeatureType;
using spark3d::kernel::Plane3;
using spark3d::kernel::Vec3;
using Kind = spark3d::document::StackNote::Kind;

/// Plates lie around the Z axis, and the screw comes from above.
class FastenerStackTest : public ::testing::Test {
protected:
    /// A 60 x 60 mm plate from `bottom` to `top` with a round hole down to `holeBottom`.
    std::string AddPlate(double bottom, double top, double hole, double holeBottom = -1.0e3) {
        FeatureNode box;
        box.type = FeatureType::Box;
        box.origin = {-30, -30, bottom};
        box.parameters = {{param::kDx, 60}, {param::kDy, 60}, {param::kDz, top - bottom}};
        const auto made = session.AddFeature(box);
        EXPECT_TRUE(made.ok) << made.error;
        const std::string body = made.affectedBodyIds.at(0);
        if (hole > 0.0) {
            FeatureNode cylinder;
            cylinder.type = FeatureType::Cylinder;
            const double end = std::max(bottom - 1.0, holeBottom);
            cylinder.origin = {0, 0, end};
            cylinder.parameters = {{param::kRadius, 0.5 * hole}, {param::kHeight, top + 1.0 - end}};
            const auto tool = session.AddFeature(cylinder);
            EXPECT_TRUE(tool.ok) << tool.error;
            FeatureNode cut;
            cut.type = FeatureType::CombineBodies;
            cut.booleanOp = spark3d::kernel::BooleanOp::Cut;
            cut.targetBodyId = body;
            cut.toolBodyIds = {tool.affectedBodyIds.at(0)};
            const auto result = session.AddFeature(cut);
            EXPECT_TRUE(result.ok) << result.error;
        }
        return body;
    }

    std::string Place(const std::string& key, double z, bool over = false) {
        FeatureNode f;
        f.type = FeatureType::Component;
        f.componentFile = key;
        f.component = library.Load(key);
        EXPECT_TRUE(f.component->error.empty()) << f.component->error;
        f.name = f.component->name + ":";
        f.plane = Plane3{{0, 0, z}, {0, 0, over ? -1.0 : 1.0}, {1, 0, 0}};
        const auto result = session.AddFeature(f);
        EXPECT_TRUE(result.ok) << result.error;
        return result.affectedFeatureIds.at(0);
    }

    FastenerStack Only() {
        const auto stacks = AnalyzeFasteners(session);
        EXPECT_EQ(stacks.size(), 1u);
        return stacks.empty() ? FastenerStack{} : stacks.front();
    }

    static std::vector<Kind> Kinds(const FastenerStack& stack) {
        std::vector<Kind> kinds;
        for (const auto& note : stack.notes) {
            kinds.push_back(note.kind);
        }
        return kinds;
    }

    DocumentSession session;
    ComponentLibrary library;
};

using Notes = std::vector<Kind>;

TEST_F(FastenerStackTest, LinesFindTheMaterialOfASolid) {
    const auto body = AddPlate(0, 10, 9);
    const auto shape = session.GetBodyShape(body);
    const auto spans = spark3d::assembly::MaterialAlong(shape.value, {{0, 0, 15}, {20, 0, 15}, {20, 0, 6}}, {0, 0, -1}, 30);
    ASSERT_TRUE(spans) << spans.error;
    EXPECT_TRUE(spans.value[0].empty());
    ASSERT_EQ(spans.value[1].size(), 1u);
    EXPECT_NEAR(spans.value[1][0].from, 5, 1e-6);
    EXPECT_NEAR(spans.value[1][0].to, 15, 1e-6);
    ASSERT_EQ(spans.value[2].size(), 1u); // It starts inside
    EXPECT_NEAR(spans.value[2][0].from, 0, 1e-6);
    EXPECT_NEAR(spans.value[2][0].to, 6, 1e-6);
    EXPECT_FALSE(spark3d::assembly::MaterialAlong({}, {{0, 0, 0}}, {0, 0, 1}, 1));
}

TEST_F(FastenerStackTest, ABoltWithWashersAndANut) {
    AddPlate(0, 10, 9);
    AddPlate(-12, 0, 9);
    Place("library:iso-7089?size=M8", 10);
    Place("library:iso-7089?size=M8", -12, true);
    Place("library:iso-4032?size=M8", -13.6, true);
    Place("library:iso-4017?size=M8&length=35", 11.6);

    const auto stack = Only();
    EXPECT_EQ(session.ListBodies().size(), 6u);
    EXPECT_EQ(stack.held.size(), 2u);
    EXPECT_EQ(stack.washers.size(), 2u);
    EXPECT_EQ(stack.nuts.size(), 1u);
    EXPECT_DOUBLE_EQ(stack.diameter, 8);
    EXPECT_DOUBLE_EQ(stack.pitch, 1.25);
    EXPECT_NEAR(stack.grip, 25.2, 1e-6);
    EXPECT_NEAR(stack.engagement, 6.8, 1e-6);
    ASSERT_TRUE(stack.protrusion);
    EXPECT_NEAR(*stack.protrusion, 3.0, 1e-6);
    EXPECT_TRUE(stack.notes.empty());
    EXPECT_FALSE(stack.betterLength);
}

TEST_F(FastenerStackTest, ThreadsCutIntoTheSolidMeasureTheSame) {
    AddPlate(0, 10, 9);
    AddPlate(-12, 0, 9);
    Place("library:iso-4032?size=M8&thread=modeled", -12, true);
    Place("library:iso-4017?size=M8&length=25&thread=modeled", 10);
    const auto stack = Only();
    EXPECT_EQ(stack.held.size(), 2u);
    EXPECT_EQ(stack.nuts.size(), 1u);
    EXPECT_EQ(Kinds(stack), Notes{Kind::TooShortForNut});
    EXPECT_EQ(stack.betterKey, "library:iso-4017?size=M8&length=35&thread=modeled");
}

TEST_F(FastenerStackTest, ABoltThatIsTooShortGetsALongerOne) {
    AddPlate(0, 10, 9);
    AddPlate(-12, 0, 9);
    Place("library:iso-4032?size=M8", -12, true);
    const auto bolt = Place("library:iso-4017?size=M8&length=25", 10);
    auto stack = Only();
    EXPECT_EQ(Kinds(stack), Notes{Kind::TooShortForNut});
    EXPECT_NEAR(stack.notes[0].value, 3.8, 1e-6);
    ASSERT_TRUE(stack.betterLength);
    EXPECT_DOUBLE_EQ(*stack.betterLength, 35); // 22 + 6.8 + 2 x 1.25 = 31.3
    EXPECT_EQ(stack.betterKey, "library:iso-4017?size=M8&length=35");

    const auto changed = session.ReplaceComponents({bolt}, library.Load(stack.betterKey));
    ASSERT_TRUE(changed.ok) << changed.error;
    stack = Only();
    EXPECT_TRUE(stack.notes.empty());
    EXPECT_FALSE(stack.betterLength);

    // It works with 60 too, but 35 is enough.
    ASSERT_TRUE(session.ReplaceComponents({bolt}, library.Load("library:iso-4017?size=M8&length=60")).ok);
    stack = Only();
    EXPECT_TRUE(stack.notes.empty());
    ASSERT_TRUE(stack.betterLength);
    EXPECT_DOUBLE_EQ(*stack.betterLength, 35);
}

TEST_F(FastenerStackTest, FastenersKnowTheirWayOut) {
    AddPlate(0, 10, 9);
    Place("library:iso-4017?size=M8&length=35", 0, true);
    const auto fasteners = spark3d::document::FastenersOf(session);
    ASSERT_EQ(fasteners.size(), 1U);
    EXPECT_EQ(fasteners.begin()->second.group, spark3d::generators::LibraryGroup::Bolts);
    EXPECT_NEAR(fasteners.begin()->second.out.z, -1.0, 1.0e-9) << "its head is below";
}

TEST_F(FastenerStackTest, TheLengthComesFromTheParts) {
    const auto wanted = [&](const char* family, const char* size, double z) {
        return spark3d::document::LengthForParts(session, {family, size, 0.0}, Plane3{{0, 0, z}, {0, 0, 1}, {1, 0, 0}});
    };
    EXPECT_FALSE(wanted("iso-4017", "M8", 10));
    AddPlate(0, 10, 9);
    AddPlate(-12, 0, 9);
    AddPlate(-60, -50, 9); // Far below, and no part of the stack
    EXPECT_EQ(wanted("iso-4017", "M8", 10), 35.0) << "22 + 7.2 for a nut + 2 x 1.25 = 31.7";
    Place("library:iso-7089?size=M8", 10);
    Place("library:iso-7089?size=M8", -12, true);
    Place("library:iso-4032?size=M8", -13.6, true);
    EXPECT_EQ(wanted("iso-4017", "M8", 11.6), 35.0) << "25.2 + 6.8 + 2 x 1.25 = 34.5";
    EXPECT_FALSE(wanted("iso-7089", "M8", 10)) << "a washer has no length";
}

TEST_F(FastenerStackTest, TheLengthFitsATappedHole) {
    AddPlate(0, 16, 9);
    AddPlate(-20, 0, 6.75, -14);
    EXPECT_EQ(spark3d::document::LengthForParts(session, {"iso-4762", "M8", 0.0}, Plane3{{0, 0, 16}, {0, 0, 1}, {1, 0, 0}}), 25.0);
}

TEST_F(FastenerStackTest, AThreadIsNoInterference) {
    AddPlate(0, 6, 9);
    const auto base = AddPlate(-20, 0, 6.75, -14);
    const auto screw = Place("library:iso-4762?size=M8&length=16", 6);
    const auto check = [&] {
        std::vector<spark3d::assembly::CheckedPart> parts;
        for (const auto& body : session.ListBodies()) {
            parts.push_back({body.id, session.GetBodyShape(body.id).value});
        }
        return spark3d::assembly::CheckClearances(parts, {});
    };
    auto report = check();
    ASSERT_EQ(report.pairs.size(), 1U);
    EXPECT_EQ(spark3d::document::LeaveOutThreads(report, session), 1);
    EXPECT_TRUE(report.pairs.empty());

    // A screw that is too long goes into the bottom of the hole, and that is wrong.
    ASSERT_TRUE(session.ReplaceComponents({screw}, library.Load("library:iso-4762?size=M8&length=25")).ok);
    report = check();
    EXPECT_EQ(spark3d::document::LeaveOutThreads(report, session), 0);
    ASSERT_EQ(report.pairs.size(), 1U);
    EXPECT_TRUE(report.pairs[0].a == base || report.pairs[0].b == base);
}

TEST_F(FastenerStackTest, AHoleThatIsTooSmallForTheThreadInterferes) {
    AddPlate(0, 6, 9);
    AddPlate(-20, 0, 5, -14);
    Place("library:iso-4762?size=M8&length=16", 6);
    std::vector<spark3d::assembly::CheckedPart> parts;
    for (const auto& body : session.ListBodies()) {
        parts.push_back({body.id, session.GetBodyShape(body.id).value});
    }
    auto report = spark3d::assembly::CheckClearances(parts, {});
    EXPECT_EQ(spark3d::document::LeaveOutThreads(report, session), 0);
    EXPECT_EQ(report.pairs.size(), 1U);
}

TEST_F(FastenerStackTest, AScrewInAThreadedHole) {
    AddPlate(0, 6, 9);
    AddPlate(-20, 0, 6.75, -14); // Drilled for the thread, 14 mm deep
    const auto screw = Place("library:iso-4762?size=M8&length=16", 6);
    auto stack = Only();
    EXPECT_TRUE(stack.notes.empty());
    EXPECT_FALSE(stack.threadedPart.empty());
    EXPECT_EQ(stack.held.size(), 1u);
    EXPECT_NEAR(stack.grip, 6, 1e-6);
    EXPECT_NEAR(stack.engagement, 10, 1e-6);
    EXPECT_FALSE(stack.protrusion);

    ASSERT_TRUE(session.ReplaceComponents({screw}, library.Load("library:iso-4762?size=M8&length=25")).ok);
    stack = Only();
    EXPECT_EQ(Kinds(stack), Notes{Kind::HitsBottom});
    EXPECT_NEAR(stack.notes[0].value, 5, 1e-6);
    ASSERT_TRUE(stack.betterLength);
    EXPECT_DOUBLE_EQ(*stack.betterLength, 14);

    ASSERT_TRUE(session.ReplaceComponents({screw}, library.Load("library:iso-4762?size=M8&length=10")).ok);
    stack = Only();
    EXPECT_EQ(Kinds(stack), Notes{Kind::ShortThread});
    EXPECT_NEAR(stack.notes[0].value, 4, 1e-6);
    ASSERT_TRUE(stack.betterLength);
    EXPECT_DOUBLE_EQ(*stack.betterLength, 14);
}

TEST_F(FastenerStackTest, SaysWhatDoesNotFit) {
    AddPlate(0, 10, 9);
    AddPlate(-12, -2, 9); // 2 mm below
    Place("library:iso-7089?size=M12", -12, true);
    Place("library:iso-4032?size=M10", -14.5, true);
    Place("library:iso-4017?size=M8&length=40", 10);
    const auto stack = Only();
    EXPECT_EQ(Kinds(stack), (Notes{Kind::OtherNut, Kind::OtherWasher, Kind::Gap}));
    EXPECT_NEAR(stack.notes[2].value, 2, 1e-6);
}

TEST_F(FastenerStackTest, FindsMissingHolesAndNuts) {
    AddPlate(0, 10, 9);
    Place("library:iso-4017?size=M8&length=20", 10);
    EXPECT_EQ(Kinds(Only()), Notes{Kind::NothingHolds});
    AddPlate(-20, 0, 0);
    const auto stack = Only();
    EXPECT_EQ(Kinds(stack), Notes{Kind::NoHole});
    EXPECT_FALSE(stack.betterLength);
}

TEST_F(FastenerStackTest, ACountersunkHeadLeavesNoGap) {
    AddPlate(0, 10, 9);
    FeatureNode cone;
    cone.type = FeatureType::Cone;
    cone.origin = {0, 0, 1};
    cone.parameters = {{param::kRadiusBottom, 0.1}, {param::kRadiusTop, 9.0}, {param::kHeight, 9.0}};
    const auto tool = session.AddFeature(cone);
    ASSERT_TRUE(tool.ok) << tool.error;
    FeatureNode cut;
    cut.type = FeatureType::CombineBodies;
    cut.booleanOp = spark3d::kernel::BooleanOp::Cut;
    cut.targetBodyId = "body_1";
    cut.toolBodyIds = {tool.affectedBodyIds.at(0)};
    ASSERT_TRUE(session.AddFeature(cut).ok);
    AddPlate(-20, 0, 6.75);
    Place("library:iso-10642?size=M8&length=20", 10);
    const auto stack = Only();
    EXPECT_EQ(Kinds(stack), Notes{});
    EXPECT_NEAR(stack.engagement, 10, 1e-6);
}

TEST_F(FastenerStackTest, ACapNutIsClosed) {
    AddPlate(0, 10, 9);
    Place("library:din-1587?size=M8", 0, true);
    Place("library:iso-4017?size=M8&length=40", 10);
    const auto stack = Only();
    EXPECT_EQ(Kinds(stack), Notes{Kind::HitsBottom});
    ASSERT_TRUE(stack.betterLength);
    EXPECT_LT(*stack.betterLength, 25);
    EXPECT_FALSE(stack.protrusion);
}

TEST_F(FastenerStackTest, InchScrewsKeepTheirUsualLengths) {
    AddPlate(0, 12.7, 7.0);
    AddPlate(-12.7, 0, 7.0);
    Place("library:asme-b18.2.2-hex?size=1/4-20 UNC", -12.7, true);
    Place("library:asme-b18.2.1-hex?size=1/4-20 UNC&length=1", 12.7);
    const auto stack = Only();
    EXPECT_EQ(Kinds(stack), Notes{Kind::TooShortForNut});
    ASSERT_TRUE(stack.betterLength);
    EXPECT_NEAR(*stack.betterLength, 1.375 * 25.4, 1e-6);
    EXPECT_EQ(stack.betterKey, "library:asme-b18.2.1-hex?size=1/4-20 UNC&length=1.375");
}

TEST_F(FastenerStackTest, CopiesAreCheckedWhereTheyAre) {
    AddPlate(0, 12, 9);
    AddPlate(-12, 0, 9);
    Place("library:iso-4032?size=M8", -12, true);
    const auto bolt = Place("library:iso-4017?size=M8&length=35", 12);
    FeatureNode row;
    row.type = FeatureType::PatternRectangular;
    row.targetBodyId = session.GetFeature(bolt)->outputBodyId;
    row.parameters = {{param::kCountX, 2}, {param::kCountY, 1}, {param::kSpacingX, 200}};
    const auto patterned = session.AddFeature(row);
    ASSERT_TRUE(patterned.ok) << patterned.error;
    FeatureNode mirror;
    mirror.type = FeatureType::Mirror;
    mirror.targetBodyId = row.targetBodyId;
    mirror.parameters = {{param::kPlane, 0}};
    const auto mirrored = session.AddFeature(mirror);
    ASSERT_TRUE(mirrored.ok) << mirrored.error;

    const auto stacks = AnalyzeFasteners(session);
    ASSERT_EQ(stacks.size(), 3u);
    const auto of = [&](const std::string& body) {
        return *std::find_if(stacks.begin(), stacks.end(), [&](const auto& s) { return s.bodyId == body; });
    };
    EXPECT_TRUE(of(row.targetBodyId).notes.empty());
    EXPECT_EQ(of(row.targetBodyId).nuts.size(), 1u);
    const auto away = of(patterned.affectedBodyIds.at(0));
    EXPECT_EQ(Kinds(away), Notes{Kind::NothingHolds});
    EXPECT_TRUE(away.held.empty());
    EXPECT_EQ(away.featureId, bolt);
    const auto below = of(mirrored.affectedBodyIds.at(0)); // Its head is where the nut is
    EXPECT_EQ(below.held.size(), 2u);
    EXPECT_NEAR(below.grip, 24, 1e-6);
}

} // namespace
