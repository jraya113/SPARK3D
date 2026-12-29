#include "sketch_model_fixture.hpp"

#include <algorithm>
#include <chrono>

namespace {

using namespace spark3d;
using namespace spark3d::document;
using namespace spark3d::tests;

class PrintFeaturesTest : public SketchModelTest {
protected:
    std::string Cylinder(double radius, double height, Vec3 origin = {}, StandardAxis axis = StandardAxis::Z) {
        FeatureNode f;
        f.type = FeatureType::Cylinder;
        f.origin = origin;
        f.direction = {axis == StandardAxis::X ? 1.0 : 0.0, axis == StandardAxis::Y ? 1.0 : 0.0, axis == StandardAxis::Z ? 1.0 : 0.0};
        f.parameters = {{"radius", radius}, {"height", height}};
        return BodyOf(Add(f));
    }
    /// A block of 40 x 30 x 20 with a hole of 8 along X in the middle.
    std::string Drilled() {
        const auto body = Box(40, 30, 20);
        const auto pin = Cylinder(4, 60, {-10, 15, 10}, StandardAxis::X);
        FeatureNode cut;
        cut.type = FeatureType::CombineBodies;
        cut.targetBodyId = body;
        cut.toolBodyIds = {pin};
        cut.booleanOp = BooleanOp::Cut;
        Add(cut);
        EXPECT_NEAR(Volume(body), 40 * (600 - 16 * kPi), 1e-6);
        return body;
    }
    static FeatureNode On(FeatureType type, const std::string& body, std::map<std::string, double> parameters = {}) {
        FeatureNode f = From(type, {}, body);
        f.parameters = std::move(parameters);
        return f;
    }
    std::string Top(const std::string& body) {
        return FaceWhere(body, [](const auto& face) { return face.surfaceType == kernel::FaceSurfaceType::Plane && face.normal.z > 0.9; });
    }
    double Overlap(const std::string& a, const std::string& b) {
        const auto common = kernel::KernelAdapter::Boolean(session.GetBodyShape(a).value, session.GetBodyShape(b).value, BooleanOp::Common);
        return common ? kernel::KernelAdapter::ComputeVolume(common.value).value : 0.0;
    }
    void ExpectSolids() {
        for (const auto& body : session.ListBodies()) {
            const auto check = kernel::KernelAdapter::Validate(session.GetBodyShape(body.id).value);
            EXPECT_TRUE(check.isValid) << body.name;
            EXPECT_EQ(check.solidCount, 1) << body.name;
        }
    }
};

TEST_F(PrintFeaturesTest, TeardropsGiveLyingHolesARoof) {
    const auto body = Drilled();
    const double before = Volume(body);
    const auto id = Add(On(FeatureType::Teardrop, body));
    // The corner between two tangents at a right angle, without the quarter of the circle
    EXPECT_NEAR(before - Volume(body), 40 * (16 - 4 * kPi), 1e-3);
    ASSERT_TRUE(session.SetParameter(id, param::kKind, static_cast<double>(TeardropKind::Flat)).ok);
    const double tip = 4 * (std::numbers::sqrt2 - 1); // How far the point stands over the hole
    EXPECT_NEAR(before - Volume(body), 40 * (16 - 4 * kPi - tip * tip), 1e-3);
    ExpectSolids();
}

TEST_F(PrintFeaturesTest, TeardropsLeaveUprightAndSmallHolesAlone) {
    const auto body = Drilled();
    EXPECT_FALSE(Fails(On(FeatureType::Teardrop, body, {{param::kAxis, 0}})).empty()) << "the hole stands upright";
    EXPECT_FALSE(Fails(On(FeatureType::Teardrop, body, {{param::kSmallest, 9}})).empty());
    auto chosen = On(FeatureType::Teardrop, body, {{param::kSmallest, 9}});
    chosen.targetFaceIds = {FaceWhere(body, [](const auto& f) { return f.surfaceType == kernel::FaceSurfaceType::Cylinder; })};
    Add(chosen);
    ExpectSolids();
}

TEST_F(PrintFeaturesTest, KnurlCutsAGripAndKeepsTheSize) {
    const auto body = Cylinder(10, 20);
    const double before = Volume(body);
    auto f = On(FeatureType::Knurl, body, {{param::kPitch, 4}, {param::kDepth, 0.8}});
    f.targetFaceId = FaceWhere(body, [](const auto& face) { return face.surfaceType == kernel::FaceSurfaceType::Cylinder; });
    const auto id = Add(f);
    EXPECT_LT(Volume(body), before - 100);
    EXPECT_GT(Volume(body), before - 20 * kPi * 20 * 0.8);
    const auto box = session.GetBodyBoundingBox(body).value;
    EXPECT_NEAR(box.max.z, 20, 1e-4);
    EXPECT_LT(box.max.x, 10.001);
    ASSERT_TRUE(session.SetParameter(id, param::kKind, static_cast<double>(KnurlKind::Straight)).ok);
    ExpectSolids();
    EXPECT_FALSE(session.SetParameter(id, param::kDepth, 12).ok) << "deeper than the part is thick";
    EXPECT_FALSE(session.SetParameter(id, param::kPitch, 0.05).ok) << "too many grooves";
}

TEST_F(PrintFeaturesTest, LighteningKeepsTheBorder) {
    const auto body = Box(120, 80, 5);
    for (const double kind : {0.0, 1.0, 2.0}) {
        auto f = On(FeatureType::Lightening, body, {{param::kKind, kind}});
        f.targetFaceId = Top(body);
        Add(f);
        EXPECT_LT(Volume(body), 0.75 * 120 * 80 * 5);
        EXPECT_GT(Volume(body), 0.2 * 120 * 80 * 5);
        for (const auto& face : session.ListFaces(body)) {
            if (std::abs(face.info.normal.z) < 0.1 && face.info.centroid.x > 0.01 && face.info.centroid.x < 119.99 &&
                face.info.centroid.y > 0.01 && face.info.centroid.y < 79.99) {
                EXPECT_GT(std::min(face.info.centroid.x, 120 - face.info.centroid.x), 3.999);
                EXPECT_GT(std::min(face.info.centroid.y, 80 - face.info.centroid.y), 3.999);
            }
        }
        ExpectSolids();
        ASSERT_TRUE(session.Undo().ok);
    }
    auto pocket = On(FeatureType::Lightening, body, {{param::kDepth, 2}});
    pocket.targetFaceId = Top(body);
    Add(pocket);
    EXPECT_GT(Volume(body), 120 * 80 * 3);
}

TEST_F(PrintFeaturesTest, BoltPocketOpensToTheSide) {
    const auto body = Box(60, 40, 20);
    const auto sketch = Sketch(Drawing().Mark({20, 20}), StandardPlane::XY, 20.0);
    const auto id = Add(From(FeatureType::BoltPocket, sketch, body));
    const double cut = 60 * 40 * 20 - Volume(body);
    // At least the hole, the head and its way to the side
    EXPECT_GT(cut, 2.5 * 2.5 * kPi * 3 + 8.5 * 3.5 * 15);
    EXPECT_LT(cut, 10 * 4.5 * 30 + 3 * 3 * kPi * 5);
    ExpectSolids();
    EXPECT_FALSE(session.SetParameter(id, param::kHeadDiameter, 4).ok) << "the head is smaller than the bolt";
}

TEST_F(PrintFeaturesTest, TwistLockGoesInAndHolds) {
    const auto lower = Box(40, 40, 20);
    const auto upper = Box(40, 40, 20, {0, 0, 20});
    auto f = From(FeatureType::TwistLock, Sketch(Drawing().Mark({20, 20}), StandardPlane::XY, 20.0), lower);
    f.toolBodyId = upper;
    const auto id = Add(f);
    EXPECT_GT(Volume(lower), 32000 + 100 * kPi * 6);
    EXPECT_LT(Volume(upper), 32000 - 100 * kPi * 6);
    EXPECT_NEAR(Overlap(lower, upper), 0, 1e-6);
    ExpectSolids();
    EXPECT_FALSE(session.SetParameter(id, param::kCount, 12).ok) << "no room to turn";
    ASSERT_TRUE(session.RemoveFeature(id).ok);
    std::swap(f.targetBodyId, f.toolBodyId);
    Add(f);
    EXPECT_LT(Volume(lower), 32000) << "the socket is in this body now";
    EXPECT_GT(Volume(upper), 32000);
    EXPECT_NEAR(Overlap(lower, upper), 0, 1e-6);
}

TEST_F(PrintFeaturesTest, EdgeJointsFitIntoEachOther) {
    const auto lower = Box(60, 30, 20);
    const auto upper = Box(60, 30, 20, {0, 0, 20});
    auto f = From(FeatureType::EdgeJoint, Sketch(Drawing().Chain({{0, 15}, {60, 15}}, false), StandardPlane::XY, 20.0), lower);
    f.toolBodyId = upper;
    const auto id = Add(f);
    EXPECT_NEAR(Volume(lower), 36000 + 2 * 8 * 3 * 3, 1);
    for (const double kind : {0.0, 1.0, 2.0}) {
        ASSERT_TRUE(session.SetParameter(id, param::kKind, kind).ok);
        ASSERT_TRUE(session.SetParameter(id, param::kCount, kind == 2.0 ? 5 : 2).ok);
        EXPECT_GT(Volume(lower), 36000);
        EXPECT_LT(Volume(upper), 36000 - (Volume(lower) - 36000)) << "the room is larger by the clearance";
        EXPECT_NEAR(Overlap(lower, upper), 0, 1e-6);
        ExpectSolids();
    }
}

TEST_F(PrintFeaturesTest, EdgeJointOnOneBody) {
    const auto body = Box(60, 30, 20);
    auto f = From(FeatureType::EdgeJoint, Sketch(Drawing().Chain({{0, 15}, {60, 15}}, false), StandardPlane::XY, 20.0), body);
    f.parameters = {{param::kMakes, 1}};
    const auto id = Add(f);
    EXPECT_LT(Volume(body), 36000);
    ASSERT_TRUE(session.SetParameter(id, param::kMakes, 0).ok);
    EXPECT_GT(Volume(body), 36000);
}

TEST_F(PrintFeaturesTest, BodyJointNeedsNoSketch) {
    const auto wall = Box(80, 40, 6);
    const auto stand = Box(60, 6, 30, {10, 17, 6});
    auto f = From(FeatureType::BodyJoint, {}, wall);
    f.toolBodyId = stand;
    const auto id = Add(f);
    for (const double kind : {0.0, 1.0, 2.0}) {
        ASSERT_TRUE(session.SetParameter(id, param::kKind, kind).ok);
        ASSERT_TRUE(session.SetParameter(id, param::kCount, kind == 0.0 ? 5 : 2).ok);
        EXPECT_GT(Volume(stand), 60 * 6 * 30);
        EXPECT_LT(Volume(wall), 80 * 40 * 6);
        EXPECT_NEAR(Overlap(wall, stand), 0, 1e-6);
        ExpectSolids();
    }
    auto itself = From(FeatureType::BodyJoint, {}, wall);
    itself.toolBodyId = wall;
    EXPECT_FALSE(Fails(itself).empty());
    const auto far = Box(10, 10, 10, {200, 0, 0});
    itself.toolBodyId = far;
    EXPECT_FALSE(Fails(itself).empty()) << "they don't meet";
}

TEST_F(PrintFeaturesTest, HingeIsTwoFreeBodies) {
    const auto id = Add(On(FeatureType::PrintHinge, {}));
    ASSERT_EQ(session.ListBodies().size(), 2U);
    EXPECT_NEAR(Overlap(BodyOf(id), BodyOf(id) + ".mate"), 0, 1e-6);
    ExpectSolids();
    EXPECT_FALSE(session.SetParameter(id, param::kCount, 4).ok) << "an even number of knuckles";
    EXPECT_FALSE(session.SetParameter(id, param::kInnerDiameter, 7.5).ok) << "the pin leaves no wall";
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_TRUE(session.ListBodies().empty()) << "both halves are one step";
}

TEST_F(PrintFeaturesTest, SplitForBedKeepsTheMaterial) {
    const auto body = Box(500, 60, 40);
    const auto id = Add(On(FeatureType::SplitForBed, body, {{param::kDiameter, 0}}));
    ASSERT_EQ(session.ListBodies().size(), 3U);
    double sum = 0.0;
    for (const auto& piece : session.ListBodies()) {
        sum += Volume(piece.id);
        const auto box = session.GetBodyBoundingBox(piece.id).value;
        EXPECT_LE(box.max.x - box.min.x, 220.001);
    }
    EXPECT_NEAR(sum, 500 * 60 * 40, 1e-3);
    ASSERT_TRUE(session.SetParameter(id, param::kDiameter, 4).ok);
    EXPECT_EQ(session.ListBodies().size(), 7U) << "three pieces and four pins";
    ExpectSolids();
    EXPECT_FALSE(session.SetParameter(id, param::kWidth, 600).ok && session.SetParameter(id, param::kLength, 600).ok) << "it fits as it is";
}

TEST_F(PrintFeaturesTest, CouponHasOneHoleForEachStep) {
    const auto id = Add(On(FeatureType::FitCoupon, {}, {{param::kCount, 5}}));
    std::vector<double> radii;
    for (const auto& face : session.ListFaces(BodyOf(id))) {
        if (face.info.surfaceType == kernel::FaceSurfaceType::Cylinder) {
            radii.push_back(0.5 * (face.info.bounds.max.x - face.info.bounds.min.x));
        }
    }
    std::sort(radii.begin(), radii.end());
    ASSERT_EQ(radii.size(), 5U);
    for (std::size_t i = 0; i < radii.size(); ++i) {
        EXPECT_NEAR(radii[i], 0.5 * (5.0 - 0.2 + 0.1 * static_cast<double>(i)), 1e-3);
    }
    ExpectSolids();
    EXPECT_FALSE(session.SetParameter(id, param::kDiameter, 0.1).ok);
}

/// Numbers from a damaged file give a message or a sound body, and never a long wait.
TEST_F(PrintFeaturesTest, OddNumbersDoNoHarm) {
    const auto lower = Box(60, 40, 20);
    const auto upper = Box(60, 40, 20, {0, 0, 20});
    const auto round = Cylinder(10, 20, {100, 0, 0});
    const auto wall = Box(80, 40, 6, {0, 100, 0});
    const auto stand = Box(60, 6, 30, {10, 117, 6});
    const auto line = Sketch(Drawing().Chain({{0, 20}, {60, 20}}, false), StandardPlane::XY, 20.0);
    const auto point = Sketch(Drawing().Mark({30, 20}), StandardPlane::XY, 20.0);

    auto knurl = On(FeatureType::Knurl, round, {{param::kPitch, 4}, {param::kDepth, 0.8}});
    knurl.targetFaceId = FaceWhere(round, [](const auto& f) { return f.surfaceType == kernel::FaceSurfaceType::Cylinder; });
    auto windows = On(FeatureType::Lightening, upper);
    windows.targetFaceId = Top(upper);
    auto joint = From(FeatureType::EdgeJoint, line, lower);
    joint.toolBodyId = upper;
    auto twist = From(FeatureType::TwistLock, point, lower);
    twist.toolBodyId = upper;
    auto bodies = From(FeatureType::BodyJoint, {}, wall);
    bodies.toolBodyId = stand;
    const std::vector<FeatureNode> steps{On(FeatureType::Teardrop, Drilled()), knurl, windows, joint, twist, bodies,
                                         From(FeatureType::BoltPocket, point, lower), On(FeatureType::PrintHinge, {}),
                                         On(FeatureType::SplitForBed, lower, {{param::kWidth, 50}, {param::kLength, 50}}), On(FeatureType::FitCoupon, {})};
    for (const auto& step : steps) {
        const auto id = Add(step);
        for (const auto name : AllowedParameters(step.type)) {
            for (const double odd : {-1.0, 0.0, 1.0e5, 1.0e9}) {
                const auto start = std::chrono::steady_clock::now();
                const auto result = session.SetParameter(id, name, odd);
                const std::chrono::duration<double> took = std::chrono::steady_clock::now() - start;
                EXPECT_LT(took.count(), 10.0) << FeatureTypeName(step.type) << " " << name << " " << odd;
                if (result.ok) {
                    EXPECT_TRUE(session.ValidateAll()) << FeatureTypeName(step.type) << " " << name << " " << odd;
                    ASSERT_TRUE(session.Undo().ok);
                }
            }
        }
        ASSERT_TRUE(session.RemoveFeature(id).ok);
    }
}

/// All steps come back from a file, with the same bodies.
TEST_F(PrintFeaturesTest, SurviveSavingAndOpening) {
    Add(On(FeatureType::Teardrop, Drilled()));
    Add(On(FeatureType::PrintHinge, {}));
    Add(On(FeatureType::FitCoupon, {}, {{param::kKind, 1}}));
    Add(On(FeatureType::SplitForBed, Box(300, 20, 20, {0, 200, 0})));
    const auto text = SerializeDocument(session.ExportState());
    ASSERT_TRUE(text.ok) << text.error;
    const auto state = ParseDocument(text.value);
    ASSERT_TRUE(state.ok) << state.error;
    DocumentSession again;
    ASSERT_TRUE(again.LoadState(state.value).ok);
    ASSERT_EQ(again.ListBodies().size(), session.ListBodies().size());
    ASSERT_EQ(again.ListFeatures().size(), session.ListFeatures().size());
    for (const auto& body : session.ListBodies()) {
        EXPECT_NEAR(again.GetBodyVolume(body.id).value, Volume(body.id), 1e-6) << body.name;
    }
    ASSERT_TRUE(again.Rebuild().ok);
}

} // namespace
