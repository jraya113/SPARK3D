#include "sketch_model_fixture.hpp"

namespace {

using namespace spark3d::tests;
using namespace spark3d::document;
using namespace spark3d;
using SketchSolidsTest = SketchModelTest;

TEST_F(SketchSolidsTest, TaperLeansOuterAndInnerSides) {
    const auto sketch = Sketch(Drawing().Rect({0, 0}, {40, 40}).Circle({20, 20}, 5));
    FeatureNode f = Extrude(sketch, ExtrudeExtent::Distance);
    f.parameters[param::kDistance] = 10;
    f.parameters[param::kTaperDeg] = 10;
    const auto id = Add(f);
    const double t = 10 * std::tan(10 * kPi / 180);
    const auto cone = [](double a, double b, double h) { return h / 3 * (a + b + std::sqrt(a * b)); };
    const double outer = cone(1600, (40 - 2 * t) * (40 - 2 * t), 10);
    const double hole = cone(25 * kPi, (5 + t) * (5 + t) * kPi, 10);
    EXPECT_NEAR(Volume(BodyOf(id)), outer - hole, 1.0e-3);

    ASSERT_TRUE(session.SetParameter(id, param::kTaperDeg, -10).ok);
    EXPECT_GT(Volume(BodyOf(id)), 16000 - 250 * kPi);
    EXPECT_FALSE(session.SetParameter(id, param::kTaperDeg, 70).ok) << "the sides would meet";
}

TEST_F(SketchSolidsTest, ExtrudeWithTwoDistances) {
    FeatureNode f = Extrude(Sketch(Drawing().Rect({0, 0}, {10, 10})), ExtrudeExtent::Distance, {},
                            BooleanOp::Fuse, ExtrudeSide::TwoDistances);
    f.parameters[param::kDistance] = 7;
    f.parameters[param::kDistance2] = 3;
    const auto box = session.GetBodyBoundingBox(BodyOf(Add(f))).value;
    EXPECT_NEAR(box.max.z, 7, 1.0e-5);
    EXPECT_NEAR(box.min.z, -3, 1.0e-5);
}

TEST_F(SketchSolidsTest, BothDirectionsLeaveNoLineOnRoundFaces) {
    FeatureNode bushing = Extrude(Sketch(Drawing().Circle({0, 0}, 10).Circle({0, 0}, 5)), ExtrudeExtent::Distance, {}, BooleanOp::Fuse, ExtrudeSide::BothSides);
    bushing.parameters[param::kDistance] = 20;
    const auto id = Add(bushing);
    const auto body = BodyOf(id);
    EXPECT_NEAR(Volume(body), 1500 * kPi, 1.0e-3);
    EXPECT_NEAR(session.GetBodyBoundingBox(body).value.min.z, -10, 1.0e-5);
    EXPECT_EQ(session.ListFaces(body).size(), 4U);
    ASSERT_TRUE(session.SetParameter(id, param::kSide, static_cast<double>(ExtrudeSide::TwoDistances)).ok);
    ASSERT_TRUE(session.SetParameter(id, param::kDistance2, 4).ok);
    EXPECT_NEAR(Volume(body), 75 * 24 * kPi, 1.0e-3);
    EXPECT_NEAR(session.GetBodyBoundingBox(body).value.min.z, -4, 1.0e-5);
    EXPECT_EQ(session.ListFaces(body).size(), 4U);

    const auto block = Box(40, 40, 10, {50, 0, 0});
    const auto middle = Sketch(Drawing().Circle({70, 20}, 5), StandardPlane::XY, 5);
    Add(Extrude(middle, ExtrudeExtent::ThroughAll, block, BooleanOp::Cut, ExtrudeSide::BothSides));
    EXPECT_NEAR(Volume(block), 16000 - 250 * kPi, 1.0e-3);
    EXPECT_EQ(session.ListFaces(block).size(), 7U);
    FeatureNode cut = From(FeatureType::CutParts, Sketch(Drawing().Circle({55, 5}, 2), StandardPlane::XY, 5), block);
    cut.parameters = {{param::kSide, static_cast<double>(ExtrudeSide::BothSides)}};
    Add(cut);
    EXPECT_EQ(session.ListFaces(block).size(), 8U);
}

TEST_F(SketchSolidsTest, OlderExtrusionsInBothDirectionsKeepTheirFaces) {
    FeatureNode f = Extrude(Sketch(Drawing().Circle({0, 0}, 10)), ExtrudeExtent::Distance, {}, BooleanOp::Fuse, ExtrudeSide::BothSides);
    f.parameters[param::kDistance] = 20;
    f.inTwoHalves = true;
    const auto old = Add(f);
    f.inTwoHalves = false;
    const auto made = Add(f);
    const auto text = SerializeDocument(session.ExportState());
    ASSERT_TRUE(text.ok) << text.error;
    const auto state = ParseDocument(text.value);
    ASSERT_TRUE(state.ok) << state.error;
    DocumentSession opened;
    ASSERT_TRUE(opened.LoadState(state.value).ok);
    EXPECT_TRUE(opened.GetFeature(old)->inTwoHalves) << "a file without the mark is from an older version";
    EXPECT_FALSE(opened.GetFeature(made)->inTwoHalves);
    for (const auto& id : {old, made}) {
        const auto before = session.ListFaces(BodyOf(id));
        const auto after = opened.ListFaces(BodyOf(id));
        ASSERT_EQ(before.size(), after.size());
        for (std::size_t i = 0; i < before.size(); ++i) {
            EXPECT_EQ(before[i].id, after[i].id);
            EXPECT_NEAR(before[i].info.centroid.z, after[i].info.centroid.z, 1.0e-9);
        }
    }
    EXPECT_GT(session.ListFaces(BodyOf(old)).size(), session.ListFaces(BodyOf(made)).size());
    EXPECT_NEAR(Volume(BodyOf(old)), Volume(BodyOf(made)), 1.0e-6);
}

TEST_F(SketchSolidsTest, ThroughAllFollowsTheBody) {
    const auto body = Box(40, 40, 10);
    const auto sketch = Sketch(Drawing().Rect({10, 10}, {20, 20}), StandardPlane::XY, 5);
    const auto up = Add(Extrude(sketch, ExtrudeExtent::ThroughAll, body, BooleanOp::Cut));
    EXPECT_NEAR(Volume(body), 15500, 1.0e-6);
    ASSERT_TRUE(session.SetParameter("feat_1", "dz", 30).ok);
    EXPECT_NEAR(Volume(body), 48000 - 2500, 1.0e-6);
    ASSERT_TRUE(session.SetParameter(up, param::kSide, static_cast<double>(ExtrudeSide::BothSides)).ok);
    EXPECT_NEAR(Volume(body), 48000 - 3000, 1.0e-6);
    const auto above = Sketch(Drawing().Rect({30, 30}, {35, 35}), StandardPlane::XY, 50);
    Fails(Extrude(above, ExtrudeExtent::ThroughAll, body, BooleanOp::Cut));
}

TEST_F(SketchSolidsTest, ExtrudeToFlatAndRoundFaces) {
    const auto body = Box(40, 40, 10, {0, 0, 20});
    const auto low = FaceWhere(body, [](const auto& f) { return f.normal.z < -0.9; });
    FeatureNode f = Extrude(Sketch(Drawing().Rect({10, 10}, {20, 20})), ExtrudeExtent::ToFace);
    f.toolBodyId = body;
    f.toolFaceId = low;
    const auto post = BodyOf(Add(f));
    EXPECT_NEAR(Volume(post), 2000, 1.0e-6);
    f.toolFaceId = FaceWhere(body, [](const auto& face) { return face.normal.x > 0.9; });
    Fails(f);
    f.toolFaceId = low;
    f.parameters[param::kSide] = static_cast<double>(ExtrudeSide::AgainstNormal);
    Fails(f);

    FeatureNode ball;
    ball.type = FeatureType::Sphere;
    ball.origin = {100, 0, 0};
    ball.parameters = {{"radius", 10}};
    const auto sphere = BodyOf(Add(ball));
    FeatureNode g = Extrude(Sketch(Drawing().Circle({100, 0}, 5), StandardPlane::XY, -30), ExtrudeExtent::ToFace);
    g.toolBodyId = sphere;
    g.toolFaceId = session.ListFaces(sphere).at(0).id;
    const double cap = 10 - std::sqrt(75.0);
    const double capVolume = kPi * cap * cap * (30 - cap) / 3;
    EXPECT_NEAR(Volume(BodyOf(Add(g))), 25 * kPi * (30 - std::sqrt(75.0)) - capVolume, 1.0e-2);
}

TEST_F(SketchSolidsTest, ExtrudeToNextStopsAtTheFirstGap) {
    // A box with a slot across it: two plates that hang together at one side.
    const auto body = Box(40, 40, 30);
    const Vec2 a = On(StandardPlane::XZ, {-1, 0, 10});
    const Vec2 b = On(StandardPlane::XZ, {30, 0, 20});
    Add(Extrude(Sketch(Drawing().Rect(a, b), StandardPlane::XZ), ExtrudeExtent::ThroughAll, body, BooleanOp::Cut));
    ASSERT_NEAR(Volume(body), 48000 - 12000, 1.0e-6);

    const auto low = Sketch(Drawing().Rect({5, 5}, {10, 10}));
    Add(Extrude(low, ExtrudeExtent::ToNext, body, BooleanOp::Cut));
    EXPECT_NEAR(Volume(body), 36000 - 250, 1.0e-6) << "only the lower plate is cut";
    const auto inSlot = Sketch(Drawing().Rect({15, 15}, {20, 20}), StandardPlane::XY, 12);
    Add(Extrude(inSlot, ExtrudeExtent::ToNext, body));
    EXPECT_NEAR(Volume(body), 36000 - 250 + 25 * 8, 1.0e-6);
    const auto above = Sketch(Drawing().Rect({15, 15}, {20, 20}), StandardPlane::XY, 40);
    Fails(Extrude(above, ExtrudeExtent::ToNext, body));
}

TEST_F(SketchSolidsTest, SweepFollowsAPathSketch) {
    const auto profile = Sketch(Drawing().Circle({0, 0}, 3).Circle({0, 0}, 2));
    const auto at = [&](double x, double z) { return On(StandardPlane::XZ, {x, 0, z}); };
    const auto path = Sketch(Drawing().Chain({at(0, 0), at(0, 30), at(40, 30)}, false), StandardPlane::XZ);
    FeatureNode f = From(FeatureType::SweepSketch, profile);
    f.referenceFeatureIds = {path};
    const auto pipe = BodyOf(Add(f));
    EXPECT_NEAR(Volume(pipe), 5 * kPi * 70, 0.05);
    const auto box = session.GetBodyBoundingBox(pipe).value;
    EXPECT_NEAR(box.max.z, 33, 0.01);
    EXPECT_NEAR(box.max.x, 40, 0.01);

    // The other direction of drawing gives the same pipe.
    const auto reversed = Sketch(Drawing().Chain({at(40, 30), at(0, 30), at(0, 0)}, false), StandardPlane::XZ);
    f.referenceFeatureIds = {reversed};
    EXPECT_NEAR(Volume(BodyOf(Add(f))), 5 * kPi * 70, 0.05);

    const auto flat = Sketch(Drawing().Chain({{0, 0}, {30, 0}}, false));
    f.referenceFeatureIds = {flat};
    Fails(f);
    const auto branched =
        Sketch(Drawing().Chain({at(0, 0), at(0, 30)}, false).Chain({at(0, 30), at(9, 40)}, false).Chain({at(0, 30), at(-9, 40)}, false), StandardPlane::XZ);
    f.referenceFeatureIds = {branched};
    Fails(f);
    EXPECT_FALSE(session.RemoveFeature(path).ok) << "the sweep needs its path";
}

TEST_F(SketchSolidsTest, SweepAlongArcAndKeepDirection) {
    const auto profile = Sketch(Drawing().Rect({-2, -2}, {2, 2}));
    const Vec2 center = On(StandardPlane::XZ, {20, 0, 0});
    const Vec2 start = On(StandardPlane::XZ, {0, 0, 0});
    const Vec2 end = On(StandardPlane::XZ, {20, 0, 20});
    // Arcs run counter-clockwise, so the order depends on how the plane is turned.
    const bool turnsLeft = (start.u - center.u) * (end.v - center.v) - (start.v - center.v) * (end.u - center.u) > 0;
    const auto path = Sketch(turnsLeft ? Drawing().Arc(center, start, end) : Drawing().Arc(center, end, start),
                             StandardPlane::XZ);
    FeatureNode f = From(FeatureType::SweepSketch, profile);
    f.referenceFeatureIds = {path};
    EXPECT_NEAR(Volume(BodyOf(Add(f))), 16 * 10 * kPi, 0.1);
    f.parameters[param::kParallel] = 1;
    EXPECT_NEAR(Volume(BodyOf(Add(f))), 16 * 20, 0.1) << "always flat, so its height counts";
}

TEST_F(SketchSolidsTest, SweepCutsAlongEdges) {
    const auto body = Box(40, 30, 10);
    std::vector<std::string> path;
    for (const auto& e : session.ListEdges(body)) {
        const auto& m = e.info.midpoint;
        if (std::abs(m.z - 10) < 1e-6 && (std::abs(m.x) < 1e-6 || std::abs(m.y - 30) < 1e-6)) {
            path.push_back(e.id);
        }
    }
    ASSERT_EQ(path.size(), 2U);
    const Vec2 a = On(StandardPlane::XZ, {-1, 0, 9});
    const Vec2 b = On(StandardPlane::XZ, {1, 0, 11});
    FeatureNode f = From(FeatureType::SweepSketch, Sketch(Drawing().Rect(a, b), StandardPlane::XZ), body, BooleanOp::Cut);
    f.toolBodyId = body;
    f.targetEdgeIds = path;
    Add(f);
    EXPECT_NEAR(Volume(body), 12000 - (30 + 39), 1.0e-3);
}

TEST_F(SketchSolidsTest, SweepTakesSizeAndTwistFromATable) {
    const auto at = [&](double x, double z) { return On(StandardPlane::XZ, {x, 0, z}); };
    FeatureNode f = From(FeatureType::SweepSketch, Sketch(Drawing().Circle({0, 0}, 10)));
    f.referenceFeatureIds = {Sketch(Drawing().Chain({at(0, 0), at(0, 90)}, false), StandardPlane::XZ)};
    f.law = {{0.0, 1.0, 0.0}, {1.0, 0.5, 0.0}};
    f.parameters = {{param::kLawStraight, 1}};
    const double cone = kPi * 90 * (100 + 50 + 25) / 3;
    const auto id = Add(f);
    EXPECT_NEAR(Volume(BodyOf(id)), cone, 0.001 * cone);
    ASSERT_TRUE(session.SetParameter(id, param::kLawStraight, 0).ok);
    const double eased = kPi * 100 * 90 * (1 - 0.5 + 0.25 * 13 / 35); // The integral of (1 - s / 2) squared, with s = 3t² - 2t³
    EXPECT_NEAR(Volume(BodyOf(id)), eased, 0.001 * eased);

    // A square bar with a waist, turned by a quarter, along an arc
    const Vec2 center = On(StandardPlane::XZ, {60, 0, 0});
    const Vec2 start = On(StandardPlane::XZ, {0, 0, 0});
    const Vec2 end = On(StandardPlane::XZ, {60, 0, 60});
    const bool turnsLeft = (start.u - center.u) * (end.v - center.v) - (start.v - center.v) * (end.u - center.u) > 0;
    f = From(FeatureType::SweepSketch, Sketch(Drawing().Rect({-5, -5}, {5, 5}).Circle({0, 0}, 2)));
    f.referenceFeatureIds = {Sketch(turnsLeft ? Drawing().Arc(center, start, end) : Drawing().Arc(center, end, start), StandardPlane::XZ)};
    f.law = {{0.0, 1.0, 0.0}, {0.5, 0.5, 45.0}, {1.0, 1.0, 90.0}};
    const auto bar = BodyOf(Add(f));
    const double full = (100 - 4 * kPi) * 30 * kPi;
    EXPECT_GT(Volume(bar), 0.3 * full);
    EXPECT_LT(Volume(bar), 0.75 * full);

    const auto text = SerializeDocument(session.ExportState());
    const auto state = ParseDocument(text.value);
    ASSERT_TRUE(state) << state.error;
    EXPECT_EQ(state.value.features.back().law, f.law);

    f.parameters[param::kTwistDeg] = 20;
    Fails(f);
    f.parameters.clear();
    f.law[1].at = 0.0;
    Fails(f);
    f.law = {{0.0, 0.0, 0.0}, {1.0, 1.0, 0.0}};
    Fails(f);
}

TEST_F(SketchSolidsTest, LoftJoinsSectionsPointsAndCenterline) {
    const auto low = Sketch(Drawing().Rect({-10, -10}, {10, 10}));
    const auto high = Sketch(Drawing().Rect({-5, -5}, {5, 5}), StandardPlane::XY, 30);
    FeatureNode f = From(FeatureType::LoftSketch, {});
    f.referenceFeatureIds = {low, high};
    EXPECT_NEAR(Volume(BodyOf(Add(f))), 7000, 1.0e-2);
    const auto tip = Sketch(Drawing().Mark({0, 0}), StandardPlane::XY, 60);
    f.referenceFeatureIds = {low, tip};
    f.parameters[param::kRuled] = 1;
    EXPECT_NEAR(Volume(BodyOf(Add(f))), 8000, 1.0e-2);
    f.referenceFeatureIds = {low, tip, high};
    Fails(f);
    f.referenceFeatureIds = {low};
    Fails(f);

    f.referenceFeatureIds = {low, high};
    f.referenceFeatureId =
        Sketch(Drawing().Chain({On(StandardPlane::XZ, {0, 0, 0}), On(StandardPlane::XZ, {0, 0, 30})}, false),
               StandardPlane::XZ);
    f.parameters.clear();
    EXPECT_NEAR(Volume(BodyOf(Add(f))), 7000, 5.0);
}

TEST_F(SketchSolidsTest, ExtrudeMakesThinWalls) {
    const auto rect = Sketch(Drawing().Rect({0, 0}, {20, 10}));
    FeatureNode f = Extrude(rect, ExtrudeExtent::Distance);
    f.parameters[param::kThickness] = 2;
    const auto id = Add(f);
    const auto body = BodyOf(id);
    EXPECT_NEAR(Volume(body), (24 * 14 - 20 * 10) * 10, 1e-3);
    ASSERT_TRUE(session.SetParameter(id, param::kWallSide, 1).ok);
    EXPECT_NEAR(Volume(body), (20 * 10 - 16 * 6) * 10, 1e-3);
    ASSERT_TRUE(session.SetParameter(id, param::kWallSide, 2).ok);
    EXPECT_NEAR(Volume(body), (22 * 12 - 18 * 8) * 10, 1e-3);
    ASSERT_TRUE(session.SetParameter(id, param::kWallSide, 1).ok);
    EXPECT_FALSE(session.SetParameter(id, param::kThickness, 6).ok) << "no room left inside";
    EXPECT_FALSE(session.SetParameter(id, param::kTaperDeg, 5).ok);

    // Both lines of a ring get a wall.
    f.referenceFeatureId = Sketch(Drawing().Circle({0, 0}, 20).Circle({0, 0}, 10), StandardPlane::XY, 50);
    EXPECT_NEAR(Volume(BodyOf(Add(f))), kPi * (22 * 22 - 400 + 144 - 100) * 10, 1e-2);

    // An open line: left of the way it runs, then right, then half on each side.
    f.referenceFeatureId = Sketch(Drawing().Chain({{0, 0}, {20, 0}, {20, 20}}, false), StandardPlane::XY, 100);
    f.parameters[param::kWallSide] = 0;
    const auto open = Add(f);
    EXPECT_NEAR(Volume(BodyOf(open)), (20 * 2 + 18 * 2) * 10, 1e-3);
    EXPECT_NEAR(session.GetBodyBoundingBox(BodyOf(open)).value.max.x, 20, 1e-3);
    ASSERT_TRUE(session.SetParameter(open, param::kWallSide, 1).ok);
    EXPECT_NEAR(Volume(BodyOf(open)), (22 * 2 + 20 * 2) * 10, 1e-3);
    ASSERT_TRUE(session.SetParameter(open, param::kWallSide, 2).ok);
    EXPECT_NEAR(Volume(BodyOf(open)), 40 * 2 * 10, 1e-3);
}

TEST_F(SketchSolidsTest, ExtrudeStartsAwayFromTheSketch) {
    const auto rect = Sketch(Drawing().Rect({0, 0}, {10, 10}));
    FeatureNode f = Extrude(rect, ExtrudeExtent::Distance);
    f.parameters[param::kStart] = static_cast<double>(ExtrudeStart::Offset);
    f.parameters[param::kOffset] = 7;
    auto box = session.GetBodyBoundingBox(BodyOf(Add(f))).value;
    EXPECT_NEAR(box.min.z, 7, 1e-6);
    EXPECT_NEAR(box.max.z, 17, 1e-6);

    const auto other = Box(5, 5, 30, {50, 0, 0});
    f.parameters = {{param::kStart, static_cast<double>(ExtrudeStart::Face)}, {param::kDistance, 4}};
    EXPECT_NE(Fails(f), "");
    f.targetFaceIds = {FaceWhere(other, [](const auto& face) { return face.normal.x > 0.9; })};
    Fails(f);
    f.targetFaceIds = {FaceWhere(other, [](const auto& face) { return face.normal.z > 0.9; })};
    const auto id = Add(f);
    box = session.GetBodyBoundingBox(BodyOf(id)).value;
    EXPECT_NEAR(box.min.z, 30, 1e-6);
    EXPECT_NEAR(box.max.z, 34, 1e-6);
    // It follows the face, and the box cannot go away without it.
    const auto maker = session.ListFeatures()[2].id;
    ASSERT_TRUE(session.SetParameter(maker, param::kDz, 40).ok);
    EXPECT_NEAR(session.GetBodyBoundingBox(BodyOf(id)).value.min.z, 40, 1e-6);
    EXPECT_FALSE(session.RemoveFeature(maker).ok);
}

TEST_F(SketchSolidsTest, SweepTwistsAndTapers) {
    const auto square = Sketch(Drawing().Rect({-5, -5}, {5, 5}));
    const auto at = [&](double x, double z) { return On(StandardPlane::XZ, {x, 0, z}); };
    FeatureNode f = From(FeatureType::SweepSketch, square);
    for (const bool backwards : {false, true}) {
        SCOPED_TRACE(backwards);
        f.referenceFeatureIds = {Sketch(backwards ? Drawing().Chain({at(0, 40), at(0, 0)}, false) : Drawing().Chain({at(0, 0), at(0, 40)}, false),
                                        StandardPlane::XZ)};
        f.parameters = {{param::kTwistDeg, 45}};
        const auto twisted = BodyOf(Add(f));
        EXPECT_NEAR(Volume(twisted), 4000, 4);
        // Its corner points along X at the top.
        EXPECT_NEAR(session.GetBodyBoundingBox(twisted).value.max.x, std::sqrt(50.0), 0.01);
        const auto top = FaceWhere(twisted, [](const auto& face) { return face.normal.z > 0.99 && face.centroid.z > 39; });
        EXPECT_FALSE(top.empty());

        f.parameters = {{param::kTwistDeg, 720}};
        EXPECT_NEAR(Volume(BodyOf(Add(f))), 4000, 15);

        f.parameters = {{param::kTaperDeg, 2}};
        const double end = 10 - 2 * 40 * std::tan(2 * kPi / 180);
        EXPECT_NEAR(Volume(BodyOf(Add(f))), 40.0 / 3 * (100 + end * end + 10 * end), 1);
        f.parameters = {{param::kTaperDeg, 10}};
        Fails(f); // Nothing would be left at the end.
    }
    f.parameters = {{param::kTwistDeg, 45}, {param::kParallel, 1}};
    Fails(f);
    f.parameters = {{param::kTwistDeg, 45}};
    f.referenceFeatureIds = {Sketch(Drawing().Chain({at(0, 0), at(0, 30), at(40, 30)}, false), StandardPlane::XZ)};
    EXPECT_NE(Fails(f).find("corners"), std::string::npos);
    f.parameters = {{param::kTaperDeg, 1}};
    EXPECT_NE(Fails(f).find("corners"), std::string::npos);
    // A bend is fine: 20 up and a quarter turn around (30, 20).
    f.referenceFeatureIds = {Sketch(Drawing().Chain({at(0, 0), at(0, 20)}, false).Arc(at(30, 20), at(0, 20), at(30, 50)), StandardPlane::XZ)};
    const double length = 20 + 15 * kPi;
    const double end = 10 - 2 * length * std::tan(kPi / 180);
    EXPECT_NEAR(Volume(BodyOf(Add(f))), length / 3 * (100 + end * end + 10 * end), 20);
    f.parameters = {{param::kTwistDeg, 90}};
    EXPECT_NEAR(Volume(BodyOf(Add(f))), length * 100, 20);
}

TEST_F(SketchSolidsTest, SweepFollowsAGuideRail) {
    const auto square = Sketch(Drawing().Rect({-5, -5}, {5, 5}));
    const auto at = [&](double x, double z) { return On(StandardPlane::XZ, {x, 0, z}); };
    const auto path = Sketch(Drawing().Chain({at(0, 0), at(0, 40)}, false), StandardPlane::XZ);
    const auto rail = Sketch(Drawing().Chain({at(5, 0), at(10, 40)}, false), StandardPlane::XZ);
    FeatureNode f = From(FeatureType::SweepSketch, square);
    f.referenceFeatureIds = {path, rail};
    f.parameters = {{param::kRails, 1}};
    const auto id = Add(f);
    EXPECT_NEAR(Volume(BodyOf(id)), 4000, 1) << "the rail only turns it";
    ASSERT_TRUE(session.SetParameter(id, param::kScaleToRail, 1).ok);
    EXPECT_NEAR(Volume(BodyOf(id)), 40.0 / 3 * (100 + 400 + 200), 5);
    EXPECT_FALSE(session.RemoveFeature(rail).ok);
    f.parameters[param::kTwistDeg] = 10;
    Fails(f);
}

TEST_F(SketchSolidsTest, LoftJoinsPointsThatBelongTogether) {
    FeatureNode f = From(FeatureType::LoftSketch, {});
    f.referenceFeatureIds = {Sketch(Drawing().Rect({-10, -10}, {10, 10})), Sketch(Drawing().Rect({-10, -10}, {10, 10}), StandardPlane::XY, 30)};
    f.parameters = {{param::kRuled, 1}};
    f.matchedPlaces = {{0.0, 0.0}};
    EXPECT_NEAR(Volume(BodyOf(Add(f))), 12000, 0.1);
    f.matchedPlaces = {{0.0, 1.0}};
    const auto turned = Add(f);
    EXPECT_NEAR(Volume(BodyOf(turned)), 8000, 0.5);

    // The points are part of the file.
    const auto text = SerializeDocument(session.ExportState());
    const auto read = ParseDocument(text.value);
    ASSERT_TRUE(read) << read.error;
    EXPECT_EQ(read.value.features.back().matchedPlaces, f.matchedPlaces);

    f.matchedPlaces = {{0.0}};
    EXPECT_NE(Fails(f).find("every section"), std::string::npos);
    f.matchedPlaces = {{0.0, 0.0}};
    f.referenceFeatureId = Sketch(Drawing().Chain({{0, 0}, {0, 30}}, false), StandardPlane::XZ);
    EXPECT_NE(Fails(f).find("centerline"), std::string::npos);
}

TEST_F(SketchSolidsTest, LoftFollowsGuideRails) {
    const auto low = Sketch(Drawing().Circle({0, 0}, 10));
    const auto high = Sketch(Drawing().Circle({0, 0}, 10), StandardPlane::XY, 40);
    const auto at = [&](double x, double z) { return On(StandardPlane::XZ, {x, 0, z}); };
    const auto bulge = [&](double side) { // An arc from the lower circle to the upper one, 5 out in the middle
        const double radius = (20.0 * 20.0 + 5.0 * 5.0) / 10.0;
        const Vec2 center = at(side * (15 - radius), 20);
        const Vec2 a = at(side * 10, 0);
        const Vec2 b = at(side * 10, 40);
        const bool left = (a.u - center.u) * (b.v - center.v) - (a.v - center.v) * (b.u - center.u) > 0;
        return Sketch(left ? Drawing().Arc(center, a, b) : Drawing().Arc(center, b, a), StandardPlane::XZ);
    };
    FeatureNode f = From(FeatureType::LoftSketch, {});
    const auto right = bulge(1);
    const auto left = bulge(-1);
    f.referenceFeatureIds = {low, high, right};
    f.parameters = {{param::kRails, 1}};
    const double plain = kPi * 100 * 40;
    auto body = BodyOf(Add(f));
    auto box = session.GetBodyBoundingBox(body).value;
    EXPECT_NEAR(box.max.x, 15, 0.02);
    EXPECT_NEAR(box.min.x, -10, 0.02) << "the other side stays";
    EXPECT_GT(Volume(body), plain + 500);

    f.referenceFeatureIds = {low, high, right, left};
    f.parameters = {{param::kRails, 2}};
    body = BodyOf(Add(f));
    box = session.GetBodyBoundingBox(body).value;
    EXPECT_NEAR(box.max.x, 15, 0.02);
    EXPECT_NEAR(box.min.x, -15, 0.02);
    EXPECT_NEAR(box.max.y, 10, 0.05);
    EXPECT_NEAR(box.max.z, 40, 1e-3);

    // A square and a circle, with a rail along a corner.
    const auto square = Sketch(Drawing().Rect({-10, -10}, {10, 10}));
    const auto small = Sketch(Drawing().Circle({0, 0}, 6), StandardPlane::XY, 30);
    f.referenceFeatureIds = {square, small, Sketch(Drawing().Chain({at(10, 0), at(12, 15), at(6, 30)}, false), StandardPlane::XZ)};
    f.parameters = {{param::kRails, 1}};
    EXPECT_NEAR(session.GetBodyBoundingBox(BodyOf(Add(f))).value.max.x, 12, 0.15);

    f.referenceFeatureIds = {low, high, Sketch(Drawing().Chain({at(20, 0), at(20, 40)}, false), StandardPlane::XZ)};
    EXPECT_NE(Fails(f).find("touch"), std::string::npos);
    f.referenceFeatureIds = {low, high, right};
    f.parameters[param::kRuled] = 1;
    Fails(f);
}

TEST_F(SketchSolidsTest, LoftControlsItsEnds) {
    const auto low = Sketch(Drawing().Circle({0, 0}, 10));
    const auto high = Sketch(Drawing().Circle({0, 0}, 5), StandardPlane::XY, 30);
    FeatureNode f = From(FeatureType::LoftSketch, {});
    f.referenceFeatureIds = {low, high};
    f.parameters = {{param::kStartWeight, 1}, {param::kEndWeight, 1}};
    const auto id = Add(f);
    // The radius runs from 10 to 5 as 10 - 5 (3t^2 - 2t^3), with a slope of 0 at both ends.
    double expected = 0.0;
    double height = 0.0;
    for (int i = 0; i < 10000; ++i) {
        const double t = (i + 0.5) / 10000;
        const double r = 10 - 5 * t * t * (3 - 2 * t);
        const double size = std::hypot(30.0, 5.0) / 30.0; // The sides start a bit faster than the height grows.
        const double rise = 30 * (size * (1 - 4 * t + 3 * t * t) + 6 * (t - t * t) + size * (3 * t * t - 2 * t));
        expected += kPi * r * r * rise / 10000;
        height += rise / 10000;
    }
    EXPECT_NEAR(height, 30, 1e-3);
    EXPECT_NEAR(Volume(BodyOf(id)), expected, 5);
    ASSERT_TRUE(session.SetParameter(id, param::kEndWeight, 0).ok);

    // A dome is much fuller than a cone.
    const auto tip = Sketch(Drawing().Mark({0, 0}), StandardPlane::XY, 10);
    f.referenceFeatureIds = {low, tip};
    f.parameters = {{param::kStartWeight, 1.5}, {param::kEndWeight, 1.5}};
    const auto dome = BodyOf(Add(f));
    EXPECT_NEAR(Volume(dome), 2.0 / 3 * kPi * 1000, 200);
    EXPECT_NEAR(session.GetBodyBoundingBox(dome).value.max.z, 10, 0.01);
}

TEST_F(SketchSolidsTest, RibFillsACorner) {
    // An L-shaped bracket, 20 wide.
    const auto at = [&](double x, double z) { return On(StandardPlane::XZ, {x, 0, z}); };
    const auto profile = Sketch(
        Drawing().Chain({at(0, 0), at(40, 0), at(40, 5), at(5, 5), at(5, 40), at(0, 40)}, true), StandardPlane::XZ);
    FeatureNode bracket = Extrude(profile, ExtrudeExtent::Distance, {}, BooleanOp::Fuse, ExtrudeSide::BothSides);
    bracket.parameters[param::kDistance] = 20;
    const auto body = BodyOf(Add(bracket));
    const double before = Volume(body);

    // The line stops short of both walls, and the rib still reaches them.
    FeatureNode rib = From(FeatureType::RibSketch, Sketch(Drawing().Chain({at(10, 20), at(20, 10)}, false), StandardPlane::XZ), body);
    rib.parameters = {{param::kThickness, 4}, {param::kFlipped, 0}};
    auto made = session.AddFeature(rib);
    if (!made.ok) {
        rib.parameters[param::kFlipped] = 1;
        made = session.AddFeature(rib);
    } else {
        ASSERT_TRUE(session.Undo().ok);
        rib.parameters[param::kFlipped] = 1;
        Fails(rib);
        rib.parameters[param::kFlipped] = 0;
        made = session.AddFeature(rib);
    }
    ASSERT_TRUE(made.ok) << made.error;
    EXPECT_NEAR(Volume(body), before + 0.5 * 20 * 20 * 4, 1.0e-3);
}

TEST_F(SketchSolidsTest, RibCrossesAPocket) {
    const auto body = Box(40, 40, 20);
    FeatureNode pocket = Extrude(Sketch(Drawing().Rect({5, 5}, {35, 35}), StandardPlane::XY, 20),
                                 ExtrudeExtent::Distance, body, BooleanOp::Cut, ExtrudeSide::AgainstNormal);
    pocket.parameters[param::kDistance] = 15;
    Add(pocket);
    const double before = Volume(body);
    FeatureNode rib = From(FeatureType::RibSketch,
                           Sketch(Drawing().Chain({{10, 20}, {30, 20}}, false), StandardPlane::XY, 15), body);
    rib.parameters = {{param::kThickness, 2}, {param::kGrow, 1}, {param::kFlipped, 1}};
    const auto id = Add(rib);
    EXPECT_NEAR(Volume(body), before + 30 * 2 * 10, 1.0e-3);
    ASSERT_TRUE(session.SetParameter(id, param::kTaperDeg, 5).ok); // Wider at the bottom, on both sides
    EXPECT_NEAR(Volume(body), before + 30 * (2 * 10 + 100 * std::tan(5 * kPi / 180)), 1.0e-3);
}

TEST_F(SketchSolidsTest, RibWithABendCrossesAPocket) {
    const auto body = Box(40, 40, 20);
    FeatureNode pocket = Extrude(Sketch(Drawing().Rect({5, 5}, {35, 35}), StandardPlane::XY, 20),
                                 ExtrudeExtent::Distance, body, BooleanOp::Cut, ExtrudeSide::AgainstNormal);
    pocket.parameters[param::kDistance] = 15;
    Add(pocket);
    const double before = Volume(body);
    FeatureNode rib = From(FeatureType::RibSketch,
                           Sketch(Drawing().Chain({{10, 20}, {20, 20}, {20, 30}}, false), StandardPlane::XY, 15), body);
    rib.parameters = {{param::kThickness, 2}, {param::kGrow, 1}, {param::kFlipped, 1}};
    Add(rib);
    EXPECT_NEAR(Volume(body), before + 30 * 2 * 10, 1.0e-3);
}

TEST_F(SketchSolidsTest, HolesFromPointsAndCircles) {
    const auto body = Box(40, 40, 10);
    const auto points = Sketch(Drawing().Mark({10, 10}).Mark({30, 10}).Mark({20, 30}), StandardPlane::XY, 10);
    FeatureNode f = From(FeatureType::Hole, points, body);
    f.parameters = {{param::kDiameter, 4}, {param::kDepth, 5}, {param::kPointAngleDeg, 90}};
    const auto id = Add(f);
    const double one = 4 * kPi * 5 + 4 * kPi * 2 / 3;
    EXPECT_NEAR(Volume(body), 16000 - 3 * one, 1.0e-3);
    ASSERT_TRUE(session.SetSketch(points, Drawing().Mark({10, 10}).Mark({30, 10}).Data()).ok);
    EXPECT_NEAR(Volume(body), 16000 - 2 * one, 1.0e-3);
    EXPECT_FALSE(session.SetSketch(points, Drawing().Mark({10, 10}).Mark({90, 10}).Data()).ok) << "misses the body";
    ASSERT_TRUE(session.SetSketch(points, Drawing().Circle({20, 20}, 9).Data()).ok);
    EXPECT_NEAR(Volume(body), 16000 - one, 1.0e-3);
    EXPECT_FALSE(session.SetParameter(id, param::kFlipped, 1).ok) << "would drill into the air";
}

TEST_F(SketchSolidsTest, NewFeaturesSurviveSaving) {
    const auto low = Sketch(Drawing().Rect({-10, -10}, {10, 10}));
    const auto high = Sketch(Drawing().Rect({-5, -5}, {5, 5}), StandardPlane::XY, 30);
    FeatureNode f = From(FeatureType::LoftSketch, {});
    f.referenceFeatureIds = {low, high};
    const auto id = Add(f);
    const auto text = SerializeDocument(session.ExportState());
    ASSERT_TRUE(text) << text.error;
    const auto state = ParseDocument(text.value);
    ASSERT_TRUE(state) << state.error;
    DocumentSession other;
    ASSERT_TRUE(other.LoadState(state.value).ok);
    EXPECT_EQ(other.GetFeature(id)->referenceFeatureIds, f.referenceFeatureIds);
    EXPECT_NEAR(other.GetBodyVolume(BodyOf(id)).value, 7000, 1.0e-2);
}

TEST_F(SketchSolidsTest, CoilWindsAroundAnAxis) {
    FeatureNode f = From(FeatureType::Coil, Sketch(Drawing().Circle({10, 0}, 1)));
    f.parameters = {{param::kPitch, 4}, {param::kTurns, 5}, {param::kAxisLine, kSketchAxisV}};
    const auto id = Add(f);
    EXPECT_NEAR(Volume(BodyOf(id)), kPi * std::hypot(20 * kPi, 4) * 5, 3);
    const auto box = session.GetBodyBoundingBox(BodyOf(id)).value;
    EXPECT_NEAR(box.max.y - box.min.y, 22, 0.05);
    ASSERT_TRUE(session.SetParameter(id, param::kLeftHanded, 1).ok);
    ASSERT_TRUE(session.SetParameter(id, param::kTaperDeg, 10).ok);
    EXPECT_FALSE(session.SetParameter(id, param::kTaperDeg, 0).ok && session.SetParameter(id, param::kPitch, 1.5).ok);
    f.referenceFeatureId = Sketch(Drawing().Circle({0, 0}, 1));
    Fails(f);
}

TEST_F(SketchSolidsTest, CoilsHaveAHeightFlatEndsAndSpirals) {
    FeatureNode f = From(FeatureType::Coil, Sketch(Drawing().Circle({10, 0}, 1)));
    f.parameters = {{param::kPitch, 4}, {param::kTurns, 5}, {param::kAxisLine, kSketchAxisV}, {param::kHeight, 30}};
    f.parameters[param::kMethod] = static_cast<double>(CoilMethod::TurnsHeight);
    const auto id = Add(f);
    const auto tall = [&]() {
        const auto box = session.GetBodyBoundingBox(BodyOf(id)).value;
        return box.max.y - box.min.y;
    };
    EXPECT_NEAR(tall(), 32, 0.05);
    ASSERT_TRUE(session.SetParameter(id, param::kMethod, static_cast<double>(CoilMethod::PitchHeight)).ok);
    EXPECT_NEAR(tall(), 32, 0.05);
    EXPECT_NEAR(Volume(BodyOf(id)), kPi * std::hypot(20 * kPi, 4) * 7.5, 5);

    ASSERT_TRUE(session.SetParameter(id, param::kMethod, 0).ok);
    ASSERT_TRUE(session.SetParameter(id, param::kEndFade, 90).ok);
    EXPECT_NEAR(tall(), 22 + 0.5, 0.05); // A quarter turn with half of the rise
    ASSERT_TRUE(session.SetParameter(id, param::kEndFlat, 45).ok);
    EXPECT_NEAR(tall(), 22 + 0.5, 0.05);
    EXPECT_NEAR(Volume(BodyOf(id)), kPi * std::hypot(20 * kPi, 4) * (5 + 0.375), 5);
    EXPECT_TRUE(session.ValidateBody(BodyOf(id)).isValid);
    EXPECT_FALSE(session.SetParameter(id, param::kEndFlat, 270).ok); // It would touch the turn below.

    f.parameters[param::kMethod] = static_cast<double>(CoilMethod::Spiral);
    const auto flat = Add(f);
    const auto box = session.GetBodyBoundingBox(BodyOf(flat)).value;
    EXPECT_NEAR(box.max.y - box.min.y, 2, 0.05);
    EXPECT_NEAR(box.max.x, 10 + 5 * 4 + 1, 0.05);
    EXPECT_NEAR(Volume(BodyOf(flat)), kPi * 2 * kPi * 20 * 5, 30);
    f.parameters[param::kPitch] = 1.5;
    Fails(f);
}

TEST_F(SketchSolidsTest, EmbossLeansItsSides) {
    const auto body = Box(40, 40, 10);
    FeatureNode f = From(FeatureType::Emboss, Sketch(Drawing().Rect({10, 10}, {20, 20}), StandardPlane::XY, 30), body);
    f.targetFaceId = FaceWhere(body, [](const auto& face) { return face.normal.z > 0.9; });
    f.parameters = {{param::kDepth, 2}, {param::kTaperDeg, 45}};
    const auto id = Add(f);
    const double pyramid = 2.0 / 3.0 * (100.0 + 60.0 + 36.0);
    EXPECT_NEAR(Volume(body), 16000 + pyramid, 1e-3);
    ASSERT_TRUE(session.SetParameter(id, param::kEngrave, 1).ok);
    EXPECT_NEAR(Volume(body), 16000 - pyramid, 1e-3);
}

TEST_F(SketchSolidsTest, ThreadsCanBeModeled) {
    const auto body = Box(40, 40, 10);
    FeatureNode hole = From(FeatureType::Hole, Sketch(Drawing().Mark({20, 20}), StandardPlane::XY, 10), body);
    hole.parameters = {{param::kDiameter, 6.8}, {param::kThroughAll, 1}};
    Add(hole);
    const double before = Volume(body);
    FeatureNode thread = From(FeatureType::Thread, {}, body);
    thread.targetFaceId = FaceWhere(body, [](const auto& f) { return f.surfaceType == kernel::FaceSurfaceType::Cylinder; });
    thread.parameters = {{param::kPitch, 1.25}, {param::kLength, 8}};
    const auto id = Add(thread);
    EXPECT_EQ(Volume(body), before);
    ASSERT_TRUE(session.SetParameter(id, param::kModeled, 1).ok);
    EXPECT_NEAR(before - Volume(body), 0.6766 * 0.703 * (3.4 + 0.27) * 2 * kPi * 8 / 1.25, 3);
}

TEST_F(SketchSolidsTest, EmbossFollowsFlatAndRoundFaces) {
    const auto body = Box(40, 40, 10);
    const auto top = Sketch(Drawing().Rect({10, 10}, {20, 20}), StandardPlane::XY, 10);
    FeatureNode f = From(FeatureType::Emboss, top, body);
    f.targetFaceId = FaceWhere(body, [](const auto& face) { return face.normal.z > 0.9; });
    f.parameters = {{param::kDepth, 2}};
    const auto id = Add(f);
    EXPECT_NEAR(Volume(body), 16200, 1e-6);
    ASSERT_TRUE(session.SetParameter(id, param::kEngrave, 1).ok);
    EXPECT_NEAR(Volume(body), 15800, 1e-6);

    FeatureNode shaft;
    shaft.type = FeatureType::Cylinder;
    shaft.origin = {100, 0, 0};
    shaft.parameters = {{"radius", 10}, {"height", 30}};
    const auto rod = BodyOf(Add(shaft));
    // Seen along Y, from outside the rod, so that the front and the back both lie in line.
    const Vec2 a = On(StandardPlane::XZ, {97, 0, 10});
    const Vec2 b = On(StandardPlane::XZ, {103, 0, 20});
    for (const double offset : {0.0, 20.0, -20.0}) {
        FeatureNode g = From(FeatureType::Emboss, Sketch(Drawing().Rect(a, b), StandardPlane::XZ, offset), rod);
        g.targetFaceId = FaceWhere(rod, [](const auto& face) { return face.surfaceType == kernel::FaceSurfaceType::Cylinder; });
        g.parameters = {{param::kDepth, 1}};
        // The area between two arcs over a strip 6 wide.
        const auto under = [](double r) { return 3 * std::sqrt(r * r - 9) + r * r * std::asin(3 / r); };
        const auto raised = Add(g);
        EXPECT_NEAR(Volume(rod) - 3000 * kPi, 10 * (under(11) - under(10)), 1e-3) << offset;
        EXPECT_NEAR(session.GetBodyBoundingBox(rod).value.max.y, offset < 0 ? 10 : 11, 0.01) << offset;
        ASSERT_TRUE(session.RemoveFeature(raised).ok);
    }
}

TEST_F(SketchSolidsTest, TextIsSavedWithItsOutlines) {
    Drawing drawing;
    SketchData data = drawing.Data();
    data.points.push_back({1, {5, 5}});
    SketchText text{2, 1, "I", "Test", 10, 90, {}};
    const std::vector<Vec2> p{{0, 0}, {2, 0}, {2, 10}, {0, 10}};
    for (std::size_t i = 0; i < 4; ++i) {
        text.outlines.push_back({kernel::SketchCurveKind::Line, {p[i], p[(i + 1) % 4]}, 0.0});
    }
    data.texts.push_back(text);
    data.nextId = 3;
    FeatureNode sketch;
    sketch.type = FeatureType::Sketch;
    sketch.sketch = std::make_shared<const SketchData>(data);
    FeatureNode f = Extrude(Add(sketch), ExtrudeExtent::Distance);
    const auto body = BodyOf(Add(f));
    EXPECT_NEAR(Volume(body), 200, 1e-6);
    EXPECT_NEAR(session.GetBodyBoundingBox(body).value.min.x, -5, 1e-5);
    const auto saved = SerializeDocument(session.ExportState());
    ASSERT_TRUE(saved) << saved.error;
    const auto state = ParseDocument(saved.value);
    ASSERT_TRUE(state) << state.error;
    DocumentSession other;
    ASSERT_TRUE(other.LoadState(state.value).ok);
    EXPECT_NEAR(other.GetBodyVolume(body).value, 200, 1e-6);
}

} // namespace
