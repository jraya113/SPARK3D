#include "sketch_model_fixture.hpp"
#include "spark3d/document/finishes.hpp"

namespace {

using namespace spark3d;
using namespace spark3d::document;
using namespace spark3d::tests;

class PartCommandTest : public SketchModelTest {
protected:
    using SketchModelTest::On;
    static FeatureNode On(FeatureType type, const std::string& body) { return From(type, {}, body); }
    std::string Top(const std::string& body) {
        return FaceWhere(body, [](const auto& face) { return face.normal.z > 0.9; });
    }
    std::string PlaneAt(StandardPlane plane, double offset) {
        FeatureNode f;
        f.type = FeatureType::WorkPlane;
        f.parameters = {{param::kPlane, static_cast<double>(plane)}, {param::kOffset, offset}};
        return Add(f);
    }
    double Area(const std::string& body) {
        double sum = 0;
        for (const auto& face : session.ListFaces(body)) {
            sum += face.info.area;
        }
        return sum;
    }
    void Set(const std::string& feature, const char* name, double value) {
        const auto result = session.SetParameter(feature, name, value);
        ASSERT_TRUE(result.ok) << name << ": " << result.error;
    }
};

double SlotArea(double length, double width) {
    return length * width + kPi * width * width / 4;
}

TEST_F(PartCommandTest, SlotOnAFace) {
    const auto body = Box(60, 40, 10);
    FeatureNode f = On(FeatureType::Slot, body);
    f.targetFaceId = Top(body);
    f.parameters = {{param::kLength, 20}, {param::kWidth, 6}, {param::kDepth, 5}};
    const auto id = Add(f);
    EXPECT_NEAR(Volume(body), 24000 - 5 * SlotArea(20, 6), 1e-3);
    Set(id, param::kTurnDeg, 30);
    Set(id, param::kOffsetU, 3);
    EXPECT_NEAR(Volume(body), 24000 - 5 * SlotArea(20, 6), 1e-3);
    Set(id, param::kHeadDiameter, 10);
    Set(id, param::kHeadDepth, 2);
    const double wide = 24000 - 3 * SlotArea(20, 6) - 2 * SlotArea(20, 10);
    Set(id, param::kKind, static_cast<double>(SlotKind::Stepped));
    EXPECT_NEAR(Volume(body), wide, 1e-3);
    const auto count = [&] { return static_cast<double>(session.ListFaces(body).size()); };
    const double top = count();
    Set(id, param::kKind, static_cast<double>(SlotKind::TSlot));
    EXPECT_NEAR(Volume(body), wide, 1e-3);
    EXPECT_NEAR(top, count(), 1);
    EXPECT_FALSE(session.SetParameter(id, param::kHeadDiameter, 5).ok) << "the wide part must be wider";
    EXPECT_FALSE(session.SetParameter(id, param::kHeadDepth, 5).ok);
    Set(id, param::kKind, 0);
    Set(id, param::kThroughAll, 1);
    EXPECT_NEAR(Volume(body), 24000 - 10 * SlotArea(20, 6), 1e-3);
}

TEST_F(PartCommandTest, SlotFollowsASketch) {
    const auto body = Box(60, 60, 10);
    FeatureNode f = From(FeatureType::Slot, Sketch(Drawing().Chain({{10, 10}, {40, 10}}, false), StandardPlane::XY, 10), body);
    f.parameters = {{param::kWidth, 6}, {param::kDepth, 4}};
    auto id = Add(f);
    EXPECT_NEAR(Volume(body), 36000 - 4 * SlotArea(30, 6), 1e-3);
    ASSERT_TRUE(session.RemoveFeature(id).ok);

    f.referenceFeatureId = Sketch(Drawing().Circle({30, 30}, 15), StandardPlane::XY, 10);
    id = Add(f);
    EXPECT_NEAR(Volume(body), 36000 - 4 * 2 * kPi * 15 * 6, 1e-3);
    ASSERT_TRUE(session.RemoveFeature(id).ok);

    f.referenceFeatureId = Sketch(Drawing().Arc({30, 30}, {45, 30}, {30, 45}), StandardPlane::XY, 10);
    id = Add(f);
    EXPECT_NEAR(Volume(body), 36000 - 4 * (kPi / 2 * 15 * 6 + kPi * 9), 1e-3);
    EXPECT_FALSE(session.SetParameter(id, param::kWidth, 32).ok) << "too tight";
    ASSERT_TRUE(session.RemoveFeature(id).ok);

    // From below, into the body
    f.referenceFeatureId = Sketch(Drawing().Arc({30, 30}, {45, 30}, {30, 45}));
    f.parameters[param::kFlipped] = 1;
    Add(f);
    EXPECT_NEAR(Volume(body), 36000 - 4 * (kPi / 2 * 15 * 6 + kPi * 9), 1e-3);
}

TEST_F(PartCommandTest, GrillHasRibsSparsIslandsAndAFrame) {
    const auto body = Box(60, 60, 4);
    FeatureNode f = From(FeatureType::Grill, Sketch(Drawing().Rect({10, 10}, {50, 50}), StandardPlane::XY, 4), body);
    const auto id = Add(f);
    const double open = 14400 - 1600 * 4;
    EXPECT_NEAR(Volume(body), open, 1e-3);

    auto grill = *session.GetFeature(id);
    const auto rib = Sketch(Drawing().Chain({{30, 5}, {30, 55}}, false), StandardPlane::XY, 4);
    const auto spar = Sketch(Drawing().Chain({{5, 30}, {55, 30}}, false), StandardPlane::XY, 4);
    ASSERT_TRUE(session.RemoveFeature(id).ok);
    f.referenceFeatureIds = {rib, spar};
    f.parameters = {{param::kRibSketches, 1}, {param::kSparSketches, 1}, {param::kThickness, 2}, {param::kThickness2, 2}};
    const auto full = Add(f);
    EXPECT_NEAR(Volume(body), open + 4 * (80 + 80 - 4), 1e-3);
    Set(full, param::kHeight, 2);
    Set(full, param::kOffset, 1);
    EXPECT_NEAR(Volume(body), open + 4 * 80 + 2 * 76, 1e-3) << "the ribs are lower than the spars";
    Set(full, param::kFrameWidth, 3);
    Set(full, param::kFrameHeight, 2);
    const double framed = Volume(body);
    EXPECT_GT(framed, open + 4 * 80 + 2 * 76 + 0.9 * (46 * 46 - 1600) * 2);
    EXPECT_LT(framed, open + 4 * 80 + 2 * 76 + 1.01 * (46 * 46 - 1600) * 2);
    EXPECT_NEAR(session.GetBodyBoundingBox(body).value.max.z, 6, 1e-6);
    ASSERT_TRUE(session.RemoveFeature(full).ok);

    // An island in the middle hangs on the ribs, and falls out without them.
    const auto island = Sketch(Drawing().Rect({25, 25}, {35, 35}), StandardPlane::XY, 4);
    f.referenceFeatureIds = {island};
    f.parameters = {{param::kIslandSketches, 1}};
    EXPECT_NE(Fails(f).find("hang free"), std::string::npos);
    f.referenceFeatureIds = {rib, island};
    f.parameters = {{param::kRibSketches, 1}, {param::kIslandSketches, 1}, {param::kThickness, 2}};
    Add(f);
    EXPECT_NEAR(Volume(body), open + 4 * (100 + 30 * 2), 1e-3);
    EXPECT_EQ(session.ValidateBody(body).solidCount, 1);
}

TEST_F(PartCommandTest, RuleFilletChoosesItsEdges) {
    const auto profile = Sketch(Drawing().Chain({{0, 0}, {40, 0}, {40, 20}, {20, 20}, {20, 40}, {0, 40}}, true));
    FeatureNode block = Extrude(profile, ExtrudeExtent::Distance);
    block.parameters[param::kDistance] = 10;
    const auto body = BodyOf(Add(block));
    const double corner = (1 - kPi / 4) * 4 * 10;
    FeatureNode f = On(FeatureType::RuleFillet, body);
    f.parameters = {{param::kRadius, 2}, {param::kWhich, static_cast<double>(FilletedBends::Inward)}};
    const auto id = Add(f);
    EXPECT_NEAR(Volume(body), 12000 + corner, 1e-3);
    Set(id, param::kWhich, static_cast<double>(FilletedBends::Outward));
    Set(id, param::kAlong, 3);
    EXPECT_NEAR(Volume(body), 12000 - 5 * corner, 1e-3);
    Set(id, param::kWhich, 0);
    EXPECT_NEAR(Volume(body), 12000 - 4 * corner, 1e-3);
    Set(id, param::kAlong, 0);
    EXPECT_LT(Volume(body), 12000 - 4 * corner);
    ASSERT_TRUE(session.RemoveFeature(id).ok);

    f.parameters = {{param::kRadius, 1}, {param::kRule, static_cast<double>(FilletRule::Faces)}};
    f.targetFaceIds = {Top(body)};
    const auto faces = Add(f);
    EXPECT_NEAR(Volume(body), 12000 - (1 - kPi / 4) * 160, 2);
    ASSERT_TRUE(session.RemoveFeature(faces).ok);

    // Only what one feature made
    FeatureNode boss = Extrude(Sketch(Drawing().Circle({10, 10}, 5), StandardPlane::XY, 10), ExtrudeExtent::Distance, body);
    boss.parameters[param::kDistance] = 8;
    const auto maker = Add(boss);
    const double before = Volume(body);
    f.targetFaceIds.clear();
    f.referenceFeatureIds = {maker};
    f.parameters = {{param::kRadius, 1}, {param::kRule, static_cast<double>(FilletRule::Features)}};
    const auto made = Add(f);
    EXPECT_NEAR(Volume(body), before, (1 - kPi / 4) * 2 * kPi * 5) << "one edge gets fuller and the other one leaner";
    EXPECT_NE(Volume(body), before);
    EXPECT_EQ(session.ListFaces(body).size(), 12U);
    // The rule still holds when the feature changes.
    Set(maker, param::kDistance, 12);
    EXPECT_EQ(session.ListFaces(body).size(), 12U);
    EXPECT_FALSE(session.SetParameter(made, param::kRadius, 30).ok);
}

TEST_F(PartCommandTest, SculptFillsBetweenSurfacesAndCuts) {
    const auto wall = [&](const Drawing& drawing, double from, double height) {
        FeatureNode f = Extrude(Sketch(drawing, StandardPlane::XY, from), ExtrudeExtent::Distance);
        f.parameters[param::kDistance] = height;
        f.parameters[param::kSurface] = 1;
        return BodyOf(Add(f));
    };
    FeatureNode f;
    f.type = FeatureType::Sculpt;
    f.toolBodyIds = {wall(Drawing().Rect({200, 0}, {220, 20}), 0, 30)};
    EXPECT_FALSE(session.AddFeature(f).ok) << "open at both ends";
    f.referenceFeatureIds = {PlaneAt(StandardPlane::XY, 5), PlaneAt(StandardPlane::XY, 15)};
    EXPECT_NEAR(Volume(BodyOf(Add(f))), 4000, 1e-3);

    const auto body = Box(40, 40, 20);
    FeatureNode cut = On(FeatureType::Sculpt, body);
    cut.booleanOp = BooleanOp::Cut;
    cut.toolBodyIds = {wall(Drawing().Chain({{10, -10}, {10, 50}}, false), -5, 40)};
    const auto id = Add(cut);
    const double one = Volume(body);
    Set(id, param::kFlipped, 1);
    EXPECT_NEAR(one + Volume(body), 32000, 1e-3);
    EXPECT_NEAR(std::min(one, Volume(body)), 8000, 1e-3);
    ASSERT_TRUE(session.RemoveFeature(id).ok);

    FeatureNode join = On(FeatureType::Sculpt, body);
    join.toolBodyIds = {wall(Drawing().Rect({10, 10}, {20, 20}), 15, 15)};
    join.referenceFeatureIds = {PlaneAt(StandardPlane::XY, 28)};
    Add(join);
    EXPECT_NEAR(Volume(body), 32000 + 800, 1e-3);
}

TEST_F(PartCommandTest, CopiesFollowTheOriginal) {
    const auto body = Box(20, 20, 10);
    const auto maker = session.ListFeatures().back().id;
    const auto copy = BodyOf(Add(On(FeatureType::CopyObject, body)));
    EXPECT_NE(copy, body);
    EXPECT_NEAR(Volume(copy), 4000, 1e-6);
    FeatureNode f = On(FeatureType::CopyObject, body);
    f.targetFaceIds = {Top(body)};
    const auto face = BodyOf(Add(f));
    EXPECT_EQ(session.ValidateBody(face).solidCount, 0);
    EXPECT_NEAR(Area(face), 400, 1e-6);
    f.targetFaceIds.clear();
    f.parameters = {{param::kSurface, 1}};
    EXPECT_NEAR(Area(BodyOf(Add(f))), 2 * 400 + 4 * 200, 1e-6);
    Set(maker, "dx", 30);
    EXPECT_NEAR(Volume(copy), 6000, 1e-6);
    EXPECT_NEAR(Area(face), 600, 1e-6);
}

TEST_F(PartCommandTest, BendPartBendsAlongALine) {
    const auto body = Box(100, 20, 4);
    FeatureNode f = From(FeatureType::BendPart, Sketch(Drawing().Chain({{50, 0}, {50, 20}}, false), StandardPlane::XY, 4), body);
    f.parameters = {{param::kRadius, 20}, {param::kAngleDeg, 90}};
    const auto id = Add(f);
    EXPECT_EQ(session.ValidateBody(body).solidCount, 1);
    EXPECT_NEAR(Volume(body), 8000, 400);
    EXPECT_GT(session.GetBodyBoundingBox(body).value.max.z, 30);
    Set(id, param::kFlipped, 1);
    EXPECT_LT(session.GetBodyBoundingBox(body).value.min.z, -25);
    // An arc of the same length gives the same bend.
    Set(id, param::kFlipped, 0);
    const double volume = Volume(body);
    Set(id, param::kArcLength, 10 * kPi);
    Set(id, param::kMethod, static_cast<double>(BendMethod::RadiusLength));
    EXPECT_NEAR(Volume(body), volume, 1e-3);
    Set(id, param::kMethod, static_cast<double>(BendMethod::LengthAngle));
    EXPECT_NEAR(Volume(body), volume, 1e-3);
    f.referenceFeatureId = Sketch(Drawing().Circle({50, 10}, 5));
    EXPECT_NE(Fails(f).find("no line"), std::string::npos);
}

TEST_F(PartCommandTest, UnwrapFlattensACylinder) {
    FeatureNode rod;
    rod.type = FeatureType::Cylinder;
    rod.direction = {0, 0, 1};
    rod.parameters = {{param::kRadius, 10}, {param::kHeight, 30}};
    const auto body = BodyOf(Add(rod));
    FeatureNode f = On(FeatureType::Unwrap, body);
    f.targetFaceIds = {FaceWhere(body, [](const auto& face) { return std::abs(face.area - 600 * kPi) < 1; })};
    const auto flat = BodyOf(Add(f));
    EXPECT_NEAR(Area(flat), 600 * kPi, 0.01 * 600 * kPi);
    const auto box = session.GetBodyBoundingBox(flat).value;
    const auto nearest = [](double low, double high) { return std::max(low, -high); };
    EXPECT_NEAR(std::max(nearest(box.min.x, box.max.x), nearest(box.min.y, box.max.y)), 20, 0.01) << "10 in front of the body";
    for (const auto& face : session.ListFaces(flat)) {
        EXPECT_EQ(face.info.surfaceType, kernel::FaceSurfaceType::Plane);
    }
    EXPECT_FALSE(session.AddFeature(On(FeatureType::Unwrap, body)).ok) << "it needs faces";
    for (const auto& face : session.ListFaces(body)) { // The side and the top, like a cup
        if (face.info.normal.z > 0.9) {
            f.targetFaceIds.push_back(face.id);
        }
    }
    ASSERT_EQ(f.targetFaceIds.size(), 2U);
    EXPECT_NE(Fails(f).find("stretch"), std::string::npos);
}

TEST_F(PartCommandTest, MarkDrawsLinesOnFaces) {
    const auto body = Box(40, 40, 10);
    const auto edges = session.ListEdges(body).size();
    // One line that ends within the face, and a circle
    FeatureNode f = From(FeatureType::Mark, Sketch(Drawing().Chain({{5, 5}, {15, 5}}, false).Circle({25, 25}, 5), StandardPlane::XY, 30), body);
    f.targetFaceIds = {Top(body)};
    Add(f);
    EXPECT_NEAR(Volume(body), 16000, 1e-6);
    EXPECT_EQ(session.ListFaces(body).size(), 7U);
    EXPECT_GE(session.ListEdges(body).size(), edges + 2);
    f.referenceFeatureId = Sketch(Drawing().Circle({200, 25}, 5));
    f.targetFaceIds = {Top(body)};
    EXPECT_FALSE(session.AddFeature(f).ok) << "beside the body";
}

TEST_F(PartCommandTest, FinishFollowsItsFacesAndIsSaved) {
    const auto body = Box(40, 40, 10);
    FeatureNode f = On(FeatureType::Finish, body);
    f.name = "Blue";
    f.text = "RAL 5015, matte";
    f.targetFaceIds = {Top(body)};
    f.parameters = {{param::kKind, static_cast<double>(FinishKind::PowderCoating)}, {param::kThickness, 0.08}, {param::kColor, 0x2271b3}};
    Add(f);
    EXPECT_NEAR(Volume(body), 16000, 1e-9);
    auto all = FinishesOf(session);
    ASSERT_EQ(all.size(), 1U);
    EXPECT_NEAR(all[0].area, 1600, 1e-6);
    EXPECT_EQ(all[0].faces.size(), 1U);

    FeatureNode split = On(FeatureType::SplitFace, body);
    split.targetFaceIds = {Top(body)};
    split.parameters = {{param::kPlane, 0}, {param::kOffset, 10}};
    Add(split);
    all = FinishesOf(session);
    EXPECT_EQ(all.at(0).faces.size(), 2U);
    EXPECT_NEAR(all.at(0).area, 1600, 1e-6);

    const auto text = SerializeDocument(session.ExportState());
    ASSERT_TRUE(text) << text.error;
    const auto state = ParseDocument(text.value);
    ASSERT_TRUE(state) << state.error;
    DocumentSession other;
    ASSERT_TRUE(other.LoadState(state.value).ok);
    const auto again = FinishesOf(other);
    ASSERT_EQ(again.size(), 1U);
    EXPECT_EQ(again[0].text, "RAL 5015, matte");
    EXPECT_EQ(again[0].kind, FinishKind::PowderCoating);
    EXPECT_EQ(again[0].color, 0x2271b3);
    EXPECT_NEAR(again[0].area, 1600, 1e-6);

    f.parameters[param::kKind] = 40;
    EXPECT_FALSE(session.AddFeature(f).ok);
}

} // namespace
