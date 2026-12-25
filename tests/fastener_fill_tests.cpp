#include "sketch_model_fixture.hpp"
#include "spark3d/document/fastener_fill.hpp"
#include "spark3d/document/generated_parts.hpp"

namespace spark3d::tests {
namespace {

class FastenerFillTest : public SketchModelTest {
protected:
    void SetUp() override {
        lower = Box(80, 40, 20);
        upper = Box(80, 40, 10, {0, 0, 20});
    }
    /// Cuts a rod out of a plate.
    void Drill(const std::string& body, double x, double diameter, double from, double height, double top = 0.0) {
        FeatureNode rod;
        rod.type = top > 0.0 ? FeatureType::Cone : FeatureType::Cylinder;
        rod.origin = {x, 20, from};
        rod.parameters = {{"height", height}};
        if (top > 0.0) {
            rod.parameters[spark3d::document::param::kRadiusBottom] = 0.5 * diameter;
            rod.parameters[spark3d::document::param::kRadiusTop] = 0.5 * top;
        } else {
            rod.parameters["radius"] = 0.5 * diameter;
        }
        FeatureNode cut;
        cut.type = FeatureType::CombineBodies;
        cut.targetBodyId = body;
        cut.toolBodyIds = {session.GetFeature(Add(rod))->outputBodyId};
        cut.booleanOp = BooleanOp::Cut;
        Add(cut);
    }
    double Of(const FeatureNode& f, const char* name) const { return f.parameters.at(name); }

    std::string lower;
    std::string upper;
};

TEST_F(FastenerFillTest, EqualHolesGetBoltsWithNuts) {
    for (const double x : {15.0, 65.0}) {
        Drill(lower, x, 9.0, -1, 22);
        Drill(upper, x, 9.0, 19, 12);
    }
    Drill(upper, 40, 7.0, 19, 12); // Ends at the plate below, so it is no hole for a screw
    const double before = Volume(lower) + Volume(upper);
    const auto plan = PlanFasteners(session);
    ASSERT_EQ(plan.joints.size(), 1U);
    EXPECT_EQ(plan.bolts, 2);
    EXPECT_EQ(plan.joints[0].targetFaceIds.size(), 2U);
    EXPECT_EQ(Of(plan.joints[0], param::kDiameter), 8.0);
    EXPECT_EQ(Of(plan.joints[0], param::kEnd), static_cast<double>(BoltEnd::Nut));
    const auto added = session.AddFeatures(plan.joints);
    ASSERT_TRUE(added.ok) << added.error;
    EXPECT_NEAR(Volume(lower) + Volume(upper), before, 1e-6) << "the holes are there already";
    EXPECT_EQ(session.ListBodies().size(), 2U + 2 * 4);
    const auto again = PlanFasteners(session);
    EXPECT_TRUE(again.joints.empty());
    EXPECT_EQ(again.filled, 2);
}

TEST_F(FastenerFillTest, ThreadsSeatsAndSinksAreSeen) {
    Drill(lower, 12, 6.8, 5, 16); // Tap drill of M8
    Drill(upper, 12, 9.0, 19, 12);
    Drill(lower, 40, 6.6, -1, 22); // M6 under a counterbore
    Drill(upper, 40, 6.6, 19, 12);
    Drill(upper, 40, 11.0, 23.5, 10);
    Drill(lower, 68, 5.5, -1, 22); // M5 with a countersink
    Drill(upper, 68, 5.5, 19, 12);
    Drill(upper, 68, 5.0, 27, 3.01, 11.02);
    const auto plan = PlanFasteners(session);
    ASSERT_EQ(plan.joints.size(), 3U) << plan.skipped;
    for (const auto& joint : plan.joints) {
        const double size = Of(joint, param::kDiameter);
        const auto head = static_cast<generators::BoltHead>(static_cast<int>(Of(joint, param::kKind)));
        const bool isTapped = Of(joint, param::kEnd) == static_cast<double>(BoltEnd::ThreadedHole);
        EXPECT_EQ(isTapped, size == 8.0);
        EXPECT_EQ(head, size == 8.0 ? generators::BoltHead::Hex : size == 6.0 ? generators::BoltHead::Socket : generators::BoltHead::Countersunk) << size;
        EXPECT_EQ(joint.targetBodyId, upper);
    }
    const double before = Volume(lower);
    const auto added = session.AddFeatures(plan.joints);
    ASSERT_TRUE(added.ok) << added.error;
    EXPECT_NEAR(Volume(lower), before, 1.0);
}

TEST_F(FastenerFillTest, BoltsEndAtTheFlangeOfABeam) {
    const auto beam = Box(80, 40, 100, {200, 0, 0});
    const auto plate = Box(80, 40, 15, {200, 0, 100});
    FeatureNode cut;
    cut.type = FeatureType::CombineBodies;
    cut.targetBodyId = beam;
    cut.toolBodyIds = {Box(100, 20, 70, {190, 25, 15})}; // Open on one side
    cut.booleanOp = BooleanOp::Cut;
    Add(cut);
    for (const auto& body : {beam, plate}) {
        FeatureNode rod;
        rod.type = FeatureType::Cylinder;
        rod.origin = {240, 32, 80};
        rod.parameters = {{"height", 50.0}, {"radius", 4.5}};
        cut.targetBodyId = body;
        cut.toolBodyIds = {session.GetFeature(Add(rod))->outputBodyId};
        Add(cut);
    }
    const double before = Volume(beam);
    const auto plan = PlanFasteners(session);
    ASSERT_EQ(plan.bolts, 1);
    ASSERT_TRUE(session.AddFeatures(plan.joints).ok);
    // 30 mm of steel, 3.2 of washers, 6.8 of nut and two turns of thread make 42.5.
    const auto bodies = session.ListBodies();
    EXPECT_TRUE(std::any_of(bodies.begin(), bodies.end(), [](const auto& b) { return b.name == "Hex bolt M8 x 45"; }));
    EXPECT_NEAR(Volume(beam), before, 1e-6) << "the other flange stays whole";
}

TEST_F(FastenerFillTest, InchSizesOnRequestAndOddHolesAreCounted) {
    Drill(lower, 20, 6.8, -1, 22);
    Drill(upper, 20, 6.8, 19, 12);
    Drill(lower, 60, 40.0 - 1.0, -1, 22);
    FastenerFillOptions options;
    options.sizes = FastenerFillOptions::Sizes::Inch;
    const auto plan = PlanFasteners(session, options);
    ASSERT_EQ(plan.joints.size(), 1U);
    EXPECT_NEAR(Of(plan.joints[0], param::kDiameter), 6.35, 1e-9);
    options.bodyIds = {"nobody"};
    EXPECT_TRUE(PlanFasteners(session, options).joints.empty());
}

} // namespace
} // namespace spark3d::tests
