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
    Add(rib);
    EXPECT_NEAR(Volume(body), before + 30 * 2 * 10, 1.0e-3);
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
