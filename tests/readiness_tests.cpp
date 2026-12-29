#include "spark3d/simulation/readiness.hpp"

#include <gtest/gtest.h>

#include <string>

namespace {

using namespace spark3d::simulation;

/// A stress study that can be calculated.
Study Ready() {
    Study s;
    s.id = 1;
    s.name = "Study 1";
    s.bodyId = "body_1";
    s.material = {"Steel", 200000.0, 0.3, 8000.0, 250.0, 50.0, 1.2e-5};
    Support fixed;
    fixed.id = 2;
    fixed.name = "Fixed 1";
    fixed.faceIds = {"body_1/face/0"};
    s.supports.push_back(fixed);
    Load force;
    force.id = 3;
    force.name = "Force 1";
    force.faceIds = {"body_1/face/5"};
    force.magnitude = 1000.0;
    s.loads.push_back(force);
    return s;
}

StudySurroundings Without(std::string face) {
    StudySurroundings around;
    around.hasFace = [face = std::move(face)](std::string_view key) { return key != face; };
    return around;
}

TEST(ReadinessTest, SaysWhatIsMissingUntilTheStudyIsReady) {
    Study s = Ready();
    EXPECT_EQ(ReadinessOf(s, {}).status, StudyStatus::NeedsSolve);
    EXPECT_TRUE(ReadinessOf(s, {}).CanSolve());

    s.supports.clear();
    auto r = ReadinessOf(s, {});
    EXPECT_EQ(r.status, StudyStatus::Incomplete);
    EXPECT_FALSE(r.CanSolve());
    EXPECT_EQ(r.reason, "Add a support that holds the part");

    s = Ready();
    s.loads.clear();
    EXPECT_EQ(ReadinessOf(s, {}).reason, "Add a load");

    s = Ready();
    s.material = {};
    EXPECT_NE(ReadinessOf(s, {}).reason.find("stiffness"), std::string::npos);
}

TEST(ReadinessTest, FollowsACalculationToItsEnd) {
    const Study s = Ready();
    StudySurroundings around;
    around.solving = true;
    EXPECT_EQ(ReadinessOf(s, around).status, StudyStatus::Solving);
    EXPECT_FALSE(ReadinessOf(s, around).CanSolve());

    around = {};
    around.hasResult = true;
    EXPECT_EQ(ReadinessOf(s, around).status, StudyStatus::Solved);
    around.outOfDate = true;
    EXPECT_EQ(ReadinessOf(s, around).status, StudyStatus::NeedsSolve);
    EXPECT_FALSE(ReadinessOf(s, around).reason.empty());

    around = {};
    around.failure = "CalculiX could not solve the study";
    EXPECT_EQ(ReadinessOf(s, around).status, StudyStatus::Failed);
    EXPECT_EQ(ReadinessOf(s, around).reason, around.failure);
    EXPECT_TRUE(ReadinessOf(s, around).CanSolve()) << "the user may try again";
}

TEST(ReadinessTest, NamesTheItemWhoseFaceIsGone) {
    const Study s = Ready();
    const auto around = Without("body_1/face/5");
    EXPECT_EQ(StatusOf(s.supports[0], around), ItemStatus::Valid);
    EXPECT_EQ(StatusOf(s.loads[0], around), ItemStatus::BrokenLink);
    const auto r = ReadinessOf(s, around);
    EXPECT_EQ(r.status, StudyStatus::BrokenLink);
    EXPECT_FALSE(r.CanSolve());
    EXPECT_NE(r.reason.find("Force 1"), std::string::npos) << r.reason;

    StudySurroundings noBody;
    noBody.hasBodies = [] { return false; };
    EXPECT_EQ(ReadinessOf(s, noBody).status, StudyStatus::BrokenLink);
}

TEST(ReadinessTest, ASuppressedItemNeitherCountsNorBreaksTheStudy) {
    Study s = Ready();
    s.loads[0].suppressed = true;
    EXPECT_EQ(StatusOf(s.loads[0], Without("body_1/face/5")), ItemStatus::Suppressed);
    EXPECT_EQ(ReadinessOf(s, {}).reason, "Add a load") << "the only load is suppressed";

    Load weight;
    weight.id = 4;
    weight.name = "Gravity";
    weight.kind = LoadKind::Gravity;
    weight.magnitude = 9.81;
    s.loads.push_back(weight);
    EXPECT_EQ(ReadinessOf(s, Without("body_1/face/5")).status, StudyStatus::NeedsSolve);
}

TEST(ReadinessTest, AnItemWithoutAFaceIsIncomplete) {
    Study s = Ready();
    s.loads[0].faceIds.clear();
    EXPECT_EQ(StatusOf(s.loads[0], {}), ItemStatus::Incomplete);
    s.localSizes.push_back({5, {"body_1/face/0"}, 0.0});
    EXPECT_EQ(StatusOf(s.localSizes[0], {}), ItemStatus::Incomplete);
}

TEST(StudyBookTest, SuppressedItemsAndProbesAreSaved) {
    StudyBook book;
    book.studies.push_back(Ready());
    book.active = 1;
    book.nextId = 4;
    EXPECT_NE(Serialize(book).find("\"version\":1"), std::string::npos) << "earlier versions can still open it";

    auto& s = book.studies[0];
    s.probes.push_back({7, "Probe 1", "body_1", {1.5, -2.0, 3.25}});
    EXPECT_NE(Serialize(book).find("\"version\":1"), std::string::npos) << "probes do not change the results";
    s.loads[0].suppressed = true;
    s.supports[0].suppressed = true;
    const auto text = Serialize(book);
    EXPECT_NE(text.find("\"version\":2"), std::string::npos) << "an earlier version would calculate with the load";
    const auto back = Parse(text);
    ASSERT_TRUE(back) << back.error;
    EXPECT_EQ(back.value.studies, book.studies);
    EXPECT_EQ(back.value.nextId, 8) << "the ID of a probe is not used again";
}

TEST(StudyPartsTest, AProbeLeavesWithItsBody) {
    Study s = Ready();
    s.others = {{"body_2", s.material}};
    s.probes = {{7, "Probe 1", "body_1", {}}, {8, "Probe 2", "body_2", {}}};
    SetBodies(s, {"body_1"});
    ASSERT_EQ(s.probes.size(), 1U);
    EXPECT_EQ(s.probes[0].name, "Probe 1");
}

} // namespace
