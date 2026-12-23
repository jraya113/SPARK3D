#include "sketch_model_fixture.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/layup.hpp"

#include <algorithm>
#include <cmath>

namespace {

using namespace spark3d;
using namespace spark3d::document;
using namespace spark3d::tests;

/// Layers on the top of a plate of 100 x 60, which is at z = 0.
class CompositeTest : public SketchModelTest {
protected:
    void SetUp() override {
        plate = Box(100, 60, 10, {0, 0, -10});
        top = FaceWhere(plate, [](const auto& face) { return face.normal.z > 0.9; });
    }
    FeatureNode On(const std::string& body, const std::string& face, std::vector<LayupPly> plies, std::vector<std::string> outlines = {}) {
        FeatureNode f = From(FeatureType::CompositeLayup, {}, body);
        f.targetFaceIds = {face};
        f.referenceFeatureIds = std::move(outlines);
        f.layup = std::make_shared<const Layup>(Layup{std::move(plies)});
        return f;
    }
    std::vector<PlyPiece> Pieces(const FeatureNode& f) {
        auto pieces = PlyPiecesOf(session, f);
        EXPECT_TRUE(pieces.ok) << pieces.error;
        return pieces.value;
    }
    /// How far the closest end of a line in the pattern is from `p`.
    static double Nearest(const kernel::PlyPattern& pattern, Vec2 p) {
        double least = 1.0e9;
        for (const auto& line : pattern.outline) {
            for (const auto& q : line) {
                least = std::min(least, std::hypot(q.u - p.u, q.v - p.v));
            }
        }
        return least;
    }

    std::string plate;
    std::string top;
};

TEST_F(CompositeTest, LayersLieOnEachOther) {
    const auto wide = Sketch(Drawing().Rect({20, 10}, {60, 50}));
    const auto narrow = Sketch(Drawing().Rect({30, 20}, {40, 40}));
    const auto across = Sketch(Drawing().Rect({50, -5}, {70, 65})); // Goes over a part of the wide one, and off the plate
    const auto id = Add(On(plate, top, {{"Cloth", 0.5, 0, -1}, {"Cloth", 0.2, 45, 0}, {"Tape", 0.1, 90, 1}, {"Tape", 0.3, 0, 2}, {"Cloth", 0.5, 0, -1}},
                           {wide, narrow, across}));
    const auto body = BodyOf(id);
    EXPECT_NE(body, plate);
    EXPECT_NEAR(Volume(body), 6000 * 1.0 + 1600 * 0.2 + 200 * 0.1 + 1200 * 0.3, 1e-3);
    const auto box = session.GetBodyBoundingBox(body).value;
    EXPECT_NEAR(box.min.z, 0, 1e-6);
    EXPECT_NEAR(box.max.z, 1.5, 1e-6) << "where the wide one and the one across meet";

    auto below = *session.GetFeature(id);
    below.parameters[param::kFlipped] = 1;
    ASSERT_TRUE(session.UpdateFeature(below).ok);
    EXPECT_NEAR(session.GetBodyBoundingBox(body).value.min.z, -1.5, 1e-6);
}

TEST_F(CompositeTest, RefusesWhatCannotBeLaid) {
    EXPECT_EQ(Fails(On(plate, top, {})), "Add at least one layer");
    EXPECT_EQ(Fails(On(plate, top, {{"Cloth", 0, 0, -1}})), "Layer 1 needs a thickness");
    EXPECT_EQ(Fails(On(plate, top, {{"Cloth", 1, 0, 3}})), "Layer 1 has lost its boundary");
    const auto away = Sketch(Drawing().Rect({200, 10}, {220, 50}));
    EXPECT_NE(Fails(On(plate, top, {{"Cloth", 1, 0, -1}, {"Cloth", 1, 0, 0}}, {away})).find("does not meet"), std::string::npos);
    const auto open = Sketch(Drawing().Chain({{10, 10}, {20, 50}}, false));
    EXPECT_NE(Fails(On(plate, top, {{"Cloth", 1, 0, 0}}, {open})).find("closed outline"), std::string::npos);
}

TEST_F(CompositeTest, PatternsHaveTheirFibersAlongX) {
    const std::vector<Vec2> corners{{10, 5}, {70, 5}, {50, 40}, {10, 55}};
    const auto outline = Sketch(Drawing().Chain(corners, true));
    const auto f = On(plate, top, {{"Tape", 0.1, 90, -1}, {"Tape", 0.1, 30, 0}, {"Tape", 0.1, 210, 0}}, {outline});
    const auto pieces = Pieces(f);
    ASSERT_EQ(pieces.size(), 3U);
    ASSERT_EQ(pieces[0].patterns.size(), 1U) << pieces[0].problem;
    EXPECT_NEAR(pieces[0].area, 6000, 1e-6);
    EXPECT_NEAR(Nearest(pieces[0].patterns[0], {30, 50}), 0, 1e-6) << "60 along the fibers and 100 across";

    ASSERT_EQ(pieces[1].patterns.size(), 1U) << pieces[1].problem;
    const auto& turned = pieces[1].patterns[0];
    EXPECT_NEAR(turned.fiber.x, std::cos(kPi / 6), 1e-9);
    EXPECT_NEAR(turned.fiber.y, 0.5, 1e-9);
    EXPECT_NEAR(turned.flat.area, pieces[1].area, 1e-4);
    // Seen from above, turned back by 30 degrees, and not mirrored
    const auto placed = [](Vec2 p, Vec2 by) {
        const double c = std::cos(kPi / 6), s = std::sin(kPi / 6);
        return Vec2{c * p.u + s * p.v + by.u, -s * p.u + c * p.v + by.v};
    };
    double best = 1e9;
    for (const auto& line : turned.outline) {
        const Vec2 first = placed(corners[0], {});
        double worst = 0.0;
        for (const auto& corner : corners) {
            worst = std::max(worst, Nearest(turned, placed(corner, {line.front().u - first.u, line.front().v - first.v})));
        }
        best = std::min(best, worst);
    }
    EXPECT_NEAR(best, 0, 1e-5);
    EXPECT_EQ(pieces[2].patterns[0].outline.size(), turned.outline.size()) << "half a turn is the same layer";
}

TEST_F(CompositeTest, AnglesAreSeenFromOutside) {
    const auto bottom = FaceWhere(plate, [](const auto& face) { return face.normal.z < -0.9; });
    const auto pieces = Pieces(On(plate, bottom, {{"Tape", 0.1, 90, -1}}));
    ASSERT_EQ(pieces[0].patterns.size(), 1U);
    EXPECT_NEAR(pieces[0].patterns[0].fiber.y, -1, 1e-9);
}

TEST_F(CompositeTest, ARoundMoldGivesAFlatPattern) {
    FeatureNode rod;
    rod.type = FeatureType::Cylinder;
    rod.parameters = {{"radius", 20}, {"height", 40}};
    const auto body = BodyOf(Add(rod));
    const auto side = FaceWhere(body, [](const auto& face) { return face.surfaceType == kernel::FaceSurfaceType::Cylinder; });
    auto f = On(body, side, {{"Tape", 0.5, 0, -1}, {"Tape", 0.5, 90, -1}});
    EXPECT_NEAR(Volume(BodyOf(Add(f))), kPi * (21 * 21 - 20 * 20) * 40, 1e-2);
    f.parameters[param::kAxis] = 2; // 0 degrees along the rod
    const auto pieces = Pieces(f);
    ASSERT_EQ(pieces[0].patterns.size(), 1U) << pieces[0].problem;
    EXPECT_NEAR(pieces[0].patterns[0].flat.largestStretch, 0, 1e-6);
    EXPECT_NEAR(Nearest(pieces[0].patterns[0], {20, 20 * kPi}), 0, 1e-3);
    EXPECT_NEAR(Nearest(pieces[1].patterns[0], {20 * kPi, 20}), 0, 1e-3);
}

TEST_F(CompositeTest, AnOutlineOnARoundMoldMakesAPad) {
    FeatureNode rod;
    rod.type = FeatureType::Cylinder;
    rod.origin = {0, 0, -20};
    rod.parameters = {{"radius", 20}, {"height", 40}};
    const auto body = BodyOf(Add(rod));
    const auto side = FaceWhere(body, [](const auto& face) { return face.surfaceType == kernel::FaceSurfaceType::Cylinder; });
    const auto outline = Sketch(Drawing().Rect({-10, -10}, {10, 10}), StandardPlane::XZ);
    const auto f = On(body, side, {{"Tape", 0.5, 0, -1}, {"Tape", 0.5, 0, 0}}, {outline});
    // Straight through the rod, so there is one pad in front and one behind, each 60 degrees wide.
    EXPECT_NEAR(Volume(BodyOf(Add(f))), kPi * (20.5 * 20.5 - 400) * 40 + 2.0 * kPi / 6 * (21 * 21 - 20.5 * 20.5) * 20, 0.5);
    const auto pieces = Pieces(f);
    ASSERT_EQ(pieces[1].patterns.size(), 2U) << pieces[1].problem;
    EXPECT_NEAR(pieces[1].area, 2 * 20 * kPi / 3 * 20, 1e-2);
}

TEST_F(CompositeTest, SaysHowMuchALayerStretches) {
    FeatureNode ball;
    ball.type = FeatureType::Sphere;
    ball.parameters = {{"radius", 50}};
    const auto body = BodyOf(Add(ball));
    const auto outline = Sketch(Drawing().Rect({10, -15}, {40, 15}), StandardPlane::XY);
    const auto face = session.ListFaces(body).front().id;
    const auto pieces = Pieces(On(body, face, {{"Cloth", 0.2, 0, -1}, {"Cloth", 0.2, 0, 0}}, {outline}));
    EXPECT_FALSE(pieces[0].problem.empty()) << "a whole ball does not lie flat";
    ASSERT_EQ(pieces[1].patterns.size(), 2U) << pieces[1].problem;
    EXPECT_GT(pieces[1].patterns[0].flat.largestStretch, 0.005);
    EXPECT_LT(pieces[1].patterns[0].flat.largestStretch, 0.2);
}

TEST_F(CompositeTest, IsSavedAndOpened) {
    const auto outline = Sketch(Drawing().Rect({20, 10}, {50, 50}));
    const auto id = Add(On(plate, top, {{"Cloth", 0.5, 45, -1}, {"Tape", 0.25, -30, 0}}, {outline}));
    const auto before = *session.GetFeature(id);
    const double volume = Volume(BodyOf(id));
    const auto text = SerializeDocument(session.ExportState());
    ASSERT_TRUE(text.ok) << text.error;
    const auto state = ParseDocument(text.value);
    ASSERT_TRUE(state.ok) << state.error;
    DocumentSession other;
    ASSERT_TRUE(other.LoadState(state.value).ok);
    const auto after = other.GetFeature(id);
    ASSERT_TRUE(after && after->layup);
    EXPECT_EQ(*after->layup, *before.layup);
    EXPECT_NEAR(other.GetBodyVolume(after->outputBodyId).value, volume, 1e-6);
    EXPECT_FALSE(ParseLayup("{}").ok);
    EXPECT_FALSE(ParseLayup("[{\"angle\": 3}]").ok);
}

TEST(LayupTest, KnowsSymmetryAndBalance) {
    Layup layup{{{"A", 0.2, 0, -1}, {"A", 0.2, 45, -1}, {"A", 0.2, -45, -1}, {"A", 0.2, 90, -1}}};
    auto facts = BalanceOf(layup);
    EXPECT_NEAR(facts.thickness, 0.8, 1e-12);
    EXPECT_TRUE(facts.isBalanced);
    EXPECT_FALSE(facts.isSymmetric);
    MirrorLayup(layup, false);
    ASSERT_EQ(layup.plies.size(), 8U);
    EXPECT_TRUE(BalanceOf(layup).isSymmetric);
    layup.plies.resize(3);
    MirrorLayup(layup, true);
    ASSERT_EQ(layup.plies.size(), 5U);
    EXPECT_TRUE(BalanceOf(layup).isSymmetric);
    layup.plies[1].angle = 30;
    EXPECT_FALSE(BalanceOf(layup).isBalanced);
    EXPECT_NEAR(FiberAngle(-90), 90, 1e-9);
    EXPECT_NEAR(FiberAngle(135), -45, 1e-9);
    EXPECT_FALSE(BalanceOf({}).isSymmetric);
}

TEST(LayupTest, WritesTheListAsATable) {
    PlyPiece piece;
    piece.number = 1;
    piece.ply = {"=Tape \"X\"", 0.25, 135, -1};
    piece.area = 10000;
    const auto csv = PlyListCsv({piece}, [](const std::string&) { return 1600.0; });
    EXPECT_NE(csv.find("1,\"'=Tape \"\"X\"\"\",0.250,-45.0,10000.0,4.00,0,0.0"), std::string::npos) << csv;
}

} // namespace
