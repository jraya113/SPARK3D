#include "sketch_model_fixture.hpp"
#include "spark3d/document/plastic_rule.hpp"

namespace {

using namespace spark3d;
using namespace spark3d::document;
using namespace spark3d::tests;

/// Two shells of 60 x 40 x 20 with walls of 2 that meet at z = 0.
class PlasticFeaturesTest : public SketchModelTest {
protected:
    void SetUp() override {
        lower = Shell({0, 0, -20}, true);
        upper = Shell({0, 0, 0}, false);
        ASSERT_NEAR(Volume(lower), kShell, 1e-6);
        ASSERT_NEAR(Volume(upper), kShell, 1e-6);
    }
    std::string Shell(Vec3 at, bool openTop) {
        const auto body = Box(60, 40, 20, at);
        FeatureNode f = From(FeatureType::Shell, {}, body);
        f.targetFaceIds = {FaceWhere(body, [&](const auto& face) { return openTop ? face.normal.z > 0.9 : face.normal.z < -0.9; })};
        f.parameters = {{param::kThickness, -2}};
        Add(f);
        return body;
    }
    FeatureNode On(FeatureType type, const Drawing& drawing, const std::string& body, const std::string& other = {}) {
        FeatureNode f = From(type, Sketch(drawing), body);
        f.toolBodyId = other;
        return f;
    }
    /// The edges of the rim of a shell, around its opening or on its outside.
    std::vector<std::string> RimOf(const std::string& body, bool inner) {
        std::vector<std::string> ids;
        for (const auto& e : session.ListEdges(body)) {
            const auto& m = e.info.midpoint;
            const bool isInner = m.x > 1 && m.x < 59 && m.y > 1 && m.y < 39;
            if (std::abs(m.z) < 1e-6 && isInner == inner) {
                ids.push_back(e.id);
            }
        }
        EXPECT_EQ(ids.size(), 4U);
        return ids;
    }
    /// The volume that two bodies share.
    double Overlap(const std::string& a, const std::string& b) {
        const auto common = kernel::KernelAdapter::Boolean(session.GetBodyShape(a).value, session.GetBodyShape(b).value, BooleanOp::Common);
        return common ? kernel::KernelAdapter::ComputeVolume(common.value).value : 0.0;
    }

    static constexpr double kShell = 60 * 40 * 20 - 56 * 36 * 18;
    std::string lower;
    std::string upper;
};

TEST_F(PlasticFeaturesTest, BossesJoinTwoShells) {
    auto f = On(FeatureType::Boss, Drawing().Mark({15, 20}).Mark({45, 20}), upper, lower);
    f.parameters = {{param::kDiameter, 9}, {param::kBore, 3.4}, {param::kHeadDiameter, 6}, {param::kHeadDepth, 5},
                    {param::kDiameterEnd, 8}, {param::kBore2, 2.4}, {param::kDepth, 12}, {param::kTaperDeg, 0}};
    const auto id = Add(f);
    const double q = kPi / 4;
    // The post is 18 long, and the wall behind it 2 thick.
    const double head = 2 * q * (81 * 18 - 3.4 * 3.4 * 5 - 36 * 13 - 36 * 2);
    const double thread = 2 * q * (64 * 18 - 2.4 * 2.4 * 12);
    EXPECT_NEAR(Volume(upper), kShell + head, 1e-3);
    EXPECT_NEAR(Volume(lower), kShell + thread, 1e-3);

    ASSERT_TRUE(session.SetParameter(id, param::kCollar, 1).ok);
    EXPECT_GT(Volume(lower), kShell + thread + 5) << "the ring that centers the other boss";
    EXPECT_LT(Volume(upper), kShell + head - 5);
    EXPECT_NEAR(Overlap(upper, lower), 0, 1e-6);
    ASSERT_TRUE(session.SetParameter(id, param::kSeat, 2).ok);
    ASSERT_TRUE(session.SetParameter(id, param::kCount, 4).ok);
    ASSERT_TRUE(session.SetParameter(id, param::kTaperDeg, 0.5).ok);
    ASSERT_TRUE(session.SetParameter(id, param::kFillet, 0.5).ok);
    EXPECT_NEAR(Overlap(upper, lower), 0, 1e-6);
    ASSERT_TRUE(session.SetParameter(id, param::kDepth, 0).ok) << "through the wall";

    // Taken away again, both bodies are as before.
    ASSERT_TRUE(session.SetSuppressed(id, true).ok);
    EXPECT_NEAR(Volume(upper), kShell, 1e-6);
    EXPECT_NEAR(Volume(lower), kShell, 1e-6);
}

TEST_F(PlasticFeaturesTest, BossesOnOneBody) {
    auto f = On(FeatureType::Boss, Drawing().Mark({30, 20}), lower);
    f.parameters = {{param::kKind, 1}, {param::kDiameterEnd, 8}, {param::kBore2, 2.4}, {param::kDepth, 12}, {param::kTaperDeg, 0}};
    const auto id = Add(f);
    EXPECT_NEAR(Volume(lower), kShell + kPi / 4 * (64 * 18 - 2.4 * 2.4 * 12), 1e-3) << "it finds the side of the body by itself";
    EXPECT_FALSE(session.SetParameter(id, param::kFlipped, 1).ok) << "there is no wall on the other side";
    EXPECT_FALSE(session.SetParameter(id, param::kBore2, 9).ok) << "a hole wider than the boss";
    EXPECT_NE(Fails(On(FeatureType::Boss, Drawing().Mark({100, 20}), lower)).find("does not reach"), std::string::npos);
    EXPECT_NE(Fails(On(FeatureType::Boss, Drawing().Rect({10, 10}, {20, 20}), lower)).find("no points"), std::string::npos);
}

TEST_F(PlasticFeaturesTest, HooksSnapIntoGrooves) {
    auto f = On(FeatureType::SnapFit, Drawing().Mark({2, 20}).Mark({58, 20}), lower, upper);
    f.parameters = {{param::kWidth, 6}, {param::kThickness, 1.5}, {param::kReach, 6}, {param::kDepth, 1},
                    {param::kLanding, 0.5}, {param::kEntryDeg, 45}, {param::kClearance, 0.2}, {param::kFillet, 0}};
    const auto id = Add(f);
    // An arm of 18 down to the floor and 7.5 up, and a hook with its slope on the outside.
    const double arm = 6 * (1.5 * (18 + 6 + 0.5) + 1 * 0.5 + (1.5 + 2.5) / 2 * 1);
    EXPECT_NEAR(Volume(lower), kShell + 2 * arm, 0.05);
    EXPECT_LT(Volume(upper), kShell - 5);
    EXPECT_NEAR(Overlap(upper, lower), 0, 1e-6);
    ASSERT_TRUE(session.SetParameter(id, param::kHoldDeg, 45).ok);
    EXPECT_NEAR(Overlap(upper, lower), 0, 1e-6);
    ASSERT_TRUE(session.SetParameter(id, param::kFillet, 0.5).ok);
    EXPECT_NEAR(Overlap(upper, lower), 0, 1e-6) << "no rounding above the parting plane";
    // Turned around, the arms stand on the rim itself, and the other wall gets room for them.
    ASSERT_TRUE(session.SetParameter(id, param::kAngleDeg, 180).ok);
    EXPECT_NEAR(Overlap(upper, lower), 0, 1e-6);
    // A quarter turn puts them half on the rim and half over the opening.
    EXPECT_FALSE(session.SetParameter(id, param::kAngleDeg, 90).ok);
    EXPECT_FALSE(session.SetParameter(id, param::kHoldDeg, 100).ok);
}

TEST_F(PlasticFeaturesTest, ArmsStandOnTheFaceOfTheirSketch) {
    // The floor of the lower shell, seen from outside, is flat and has no gap to the sketch.
    auto f = From(FeatureType::SnapFit, Sketch(Drawing().Mark({30, 20}), spark3d::document::StandardPlane::XY, -20.0), lower);
    f.parameters = {{param::kWidth, 6}, {param::kThickness, 1.5}, {param::kReach, 6}, {param::kDepth, 1},
                    {param::kLanding, 0.5}, {param::kEntryDeg, 45}, {param::kFillet, 0}};
    const auto id = Add(f);
    EXPECT_NEAR(Volume(lower), kShell + 6 * (1.5 * 6.5 + 1 * 0.5 + (1.5 + 2.5) / 2 * 1), 0.05);
    ASSERT_TRUE(session.RemoveFeature(id).ok);
    // Half of this arm would hang over the edge.
    auto beside = From(FeatureType::SnapFit, Sketch(Drawing().Mark({30, 1}), spark3d::document::StandardPlane::XY, -20.0), lower);
    beside.parameters = f.parameters;
    beside.parameters[param::kAngleDeg] = 90;
    EXPECT_NE(Fails(beside).find("does not reach"), std::string::npos);
}

TEST_F(PlasticFeaturesTest, LoopsSnapOverWedges) {
    auto f = On(FeatureType::SnapFit, Drawing().Mark({57.8, 20}), lower, upper);
    f.parameters = {{param::kKind, 1}, {param::kWidth, 8}, {param::kThickness, 1.5}, {param::kReach, 8}, {param::kFillet, 0}};
    Add(f);
    EXPECT_GT(Volume(lower), kShell + 200);
    EXPECT_GT(Volume(upper), kShell + 3) << "the wedge on the wall";
    EXPECT_NEAR(Overlap(upper, lower), 0, 1e-6);
    f.parameters[param::kWidth] = 3;
    EXPECT_NE(Fails(f).find("too narrow"), std::string::npos);
}

TEST_F(PlasticFeaturesTest, LipsFitIntoGrooves) {
    FeatureNode f = From(FeatureType::Lip, {}, lower);
    f.targetEdgeIds = RimOf(lower, true);
    f.toolBodyId = upper;
    f.parameters = {{param::kWidth, 1}, {param::kHeight, 1.5}, {param::kClearance, 0}};
    const auto id = Add(f);
    const double strip = 2 * (56 + 36) + kPi / 4 * 4; // Its outer corners are round
    EXPECT_NEAR(Volume(lower), kShell + 1.5 * strip, 1e-3);
    EXPECT_NEAR(Volume(upper), 2 * kShell - Volume(lower), 1e-3);
    ASSERT_TRUE(session.SetParameter(id, param::kClearance, 0.1).ok);
    ASSERT_TRUE(session.SetParameter(id, param::kTaperDeg, 3).ok);
    EXPECT_NEAR(Overlap(upper, lower), 0, 1e-6);
    EXPECT_FALSE(session.SetParameter(id, param::kTaperDeg, 40).ok);
    ASSERT_TRUE(session.RemoveFeature(id).ok);

    f.toolBodyId.clear();
    f.parameters = {{param::kKind, 1}, {param::kWidth, 1}, {param::kHeight, 1}, {param::kClearance, 0}};
    f.targetEdgeIds = RimOf(lower, false);
    const auto groove = Add(f);
    EXPECT_NEAR(Volume(lower), kShell - (60 * 40 - 58 * 38), 1e-3);
    ASSERT_TRUE(session.RemoveFeature(groove).ok);

    // One edge alone lies on two flat faces, so the rim is needed too.
    f.targetEdgeIds.resize(1);
    EXPECT_NE(Fails(f).find("Select the rim"), std::string::npos);
    f.targetFaceId = FaceWhere(lower, [](const auto& face) { return face.normal.z > 0.9 && std::abs(face.centroid.z) < 1e-6; });
    ASSERT_TRUE(session.RemoveFeature(Add(f)).ok);

    // The rim alone is enough for a lip all the way around.
    f.targetEdgeIds.clear();
    f.parameters = {{param::kWidth, 1}, {param::kHeight, 1}, {param::kClearance, 0}};
    const auto around = Add(f);
    EXPECT_NEAR(Volume(lower), kShell + strip, 1e-3);
    ASSERT_TRUE(session.SetParameter(around, param::kOutside, 1).ok);
    EXPECT_NEAR(Volume(lower), kShell + 60 * 40 - 58 * 38, 1e-3);
}

TEST_F(PlasticFeaturesTest, RestsStandOnRoundWalls) {
    FeatureNode rod;
    rod.type = FeatureType::Cylinder;
    rod.origin = {100, 0, 0};
    rod.direction = {0, 1, 0};
    rod.parameters = {{param::kRadius, 20}, {param::kHeight, 50}};
    const auto body = session.GetFeature(Add(rod))->outputBodyId;
    FeatureNode shell = From(FeatureType::Shell, {}, body);
    shell.targetFaceIds = {FaceWhere(body, [](const auto& face) { return face.normal.y > 0.9; })};
    shell.parameters = {{param::kThickness, -2}};
    Add(shell);
    const double before = Volume(body);

    FeatureNode f = From(FeatureType::Rest, Sketch(Drawing().Rect({92, 15}, {108, 35}), StandardPlane::XY, 12), body);
    f.parameters = {{param::kThickness, 2}, {param::kFlipped, 1}, {param::kClearAbove, 0}, {param::kHollow, 0}};
    const auto id = Add(f);
    const double solid = Volume(body);
    EXPECT_GT(solid, before + 1000);
    ASSERT_TRUE(session.SetParameter(id, param::kHollow, 1).ok);
    EXPECT_LT(Volume(body), solid - 700);
    EXPECT_GT(Volume(body), before);
    ASSERT_TRUE(session.SetParameter(id, param::kTaperDeg, 2).ok);
    EXPECT_FALSE(session.SetParameter(id, param::kThickness, 9).ok) << "nothing would be left to hollow out";

    // Outside the wall, what stands over the landing goes away.
    ASSERT_TRUE(session.RemoveFeature(id).ok);
    f = From(FeatureType::Rest, Sketch(Drawing().Rect({92, 15}, {108, 35}), StandardPlane::XY, 22), body);
    f.parameters = {{param::kThickness, 2}, {param::kHollow, 0}};
    Add(f);
    EXPECT_NEAR(session.GetBodyBoundingBox(body).value.max.z, 22, 1e-6);
    EXPECT_NEAR(session.GetBodyBoundingBox(body).value.min.z, -20, 1e-6);
    const double filled = Volume(body);
    ASSERT_TRUE(session.SetParameter(session.ListFeatures().back().id, param::kHollow, 1).ok);
    EXPECT_GT(Volume(body), filled - 16 * 20 * 4) << "the wall on the far side stays whole";
}

TEST(PlasticRuleTest, IsKeptAsParameters) {
    DocumentSession session;
    EXPECT_FALSE(FindPlasticRule(session.ListGlobalParameters()));
    PlasticRule rule;
    rule.wall = 1.6;
    ASSERT_TRUE(session.SetGlobalParameters(PlasticParameters(rule, std::nullopt)).ok);
    ASSERT_TRUE(session.SetGlobalParameter(kPlasticRadius, "PlasticWall / 4").ok);
    auto now = FindPlasticRule(session.ListGlobalParameters());
    ASSERT_TRUE(now);
    EXPECT_NEAR(now->radius, 0.4, 1e-9);

    // Only what changed is written, so the formula stays.
    auto wanted = *now;
    wanted.wall = 2.4;
    const auto inputs = PlasticParameters(wanted, now);
    ASSERT_EQ(inputs.size(), 1U);
    ASSERT_TRUE(session.SetGlobalParameters(inputs).ok);
    EXPECT_NEAR(FindPlasticRule(session.ListGlobalParameters())->radius, 0.6, 1e-9);
    for (const auto& plastic : Plastics()) {
        EXPECT_LT(plastic.leastWall, plastic.mostWall) << plastic.name;
        EXPECT_TRUE(plastic.screwHole > 0.6 && plastic.screwHole < 0.95) << plastic.name;
    }
}

TEST_F(PlasticFeaturesTest, AreSavedAndOpened) {
    auto f = On(FeatureType::Boss, Drawing().Mark({15, 20}), upper, lower);
    Add(f);
    const double head = Volume(upper);
    const double thread = Volume(lower);
    const auto text = SerializeDocument(session.ExportState());
    ASSERT_TRUE(text.ok) << text.error;
    DocumentSession other;
    const auto state = ParseDocument(text.value);
    ASSERT_TRUE(state.ok) << state.error;
    ASSERT_TRUE(other.LoadState(state.value).ok);
    std::swap(session, other);
    EXPECT_NEAR(Volume(upper), head, 1e-6);
    EXPECT_NEAR(Volume(lower), thread, 1e-6);
}

} // namespace
