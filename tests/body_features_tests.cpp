#include "sketch_model_fixture.hpp"
#include "spark3d/kernel/shape_placement.hpp"

namespace {

using namespace spark3d;
using namespace spark3d::document;
using namespace spark3d::tests;

class BodyFeaturesTest : public SketchModelTest {
protected:
    using SketchModelTest::On;
    static FeatureNode On(FeatureType type, const std::string& body) { return From(type, {}, body); }

    std::string AddHole(const std::string& body, Vec2 at, double diameter = 4) {
        FeatureNode f = From(FeatureType::Hole, Sketch(Drawing().Mark(at), StandardPlane::XY, 10), body);
        f.parameters = {{param::kDiameter, diameter}, {param::kThroughAll, 1}};
        return Add(f);
    }
    /// The edge of a body whose middle is at `at`.
    std::string EdgeAt(const std::string& body, Vec3 at) {
        for (const auto& e : session.ListEdges(body)) {
            const auto& m = e.info.midpoint;
            if (std::abs(m.x - at.x) + std::abs(m.y - at.y) + std::abs(m.z - at.z) < 1e-6) {
                return e.id;
            }
        }
        ADD_FAILURE() << "no such edge";
        return {};
    }
};

constexpr double kHole = 4 * kPi * 10;

TEST_F(BodyFeaturesTest, FilletsHaveAWidthOrAMiddle) {
    const auto body = Box(40, 40, 10);
    FeatureNode f = On(FeatureType::Fillet, body);
    f.targetEdgeIds = {EdgeAt(body, {20, 0, 10})};
    f.parameters = {{param::kRadius, 3 * std::sqrt(2.0)}, {param::kChord, 1}};
    const auto id = Add(f);
    EXPECT_NEAR(Volume(body), 16000 - (1 - kPi / 4) * 9 * 40, 1e-2) << "a width of 3 sqrt(2) is a radius of 3 at a right angle";
    ASSERT_TRUE(session.RemoveFeature(id).ok);

    f.parameters = {{param::kRadius, 2}, {param::kMiddleRadius, 4}};
    const auto middle = Add(f);
    const double same = 16000 - (1 - kPi / 4) * 40 * 4;
    const double most = 16000 - (1 - kPi / 4) * 40 * 16;
    const double full = Volume(body);
    EXPECT_LT(full, same - 50);
    EXPECT_GT(full, most + 20);
    ASSERT_TRUE(session.SetParameter(middle, param::kRadius2, 4).ok);
    EXPECT_LT(Volume(body), full - 20);
    ASSERT_TRUE(session.SetParameter(middle, param::kMiddleAt, 25).ok);
    const double early = Volume(body);
    ASSERT_TRUE(session.SetParameter(middle, param::kMiddleAt, 75).ok);
    EXPECT_GT(Volume(body), early + 20) << "it gets wide later";
    const double late = Volume(body);
    ASSERT_TRUE(session.SetParameter(middle, param::kFlipped, 1).ok);
    EXPECT_NEAR(Volume(body), late, 0.5) << "the same shape, seen from the other end";
    EXPECT_FALSE(session.SetParameter(middle, param::kMiddleAt, 100).ok);
}

TEST_F(BodyFeaturesTest, DraftLeansFacesFromAPlaneOrBothWays) {
    const auto body = Box(40, 40, 20);
    const auto sides = [&] {
        std::vector<std::string> ids;
        for (const auto& face : session.ListFaces(body)) {
            if (std::abs(face.info.normal.z) < 0.5) {
                ids.push_back(face.id);
            }
        }
        return ids;
    };
    const double lean = std::tan(5 * kPi / 180);
    const auto frustum = [](double low, double high, double height) { return height / 3 * (low * low + high * high + low * high); };
    FeatureNode f = On(FeatureType::Draft, body);
    f.targetFaceIds = sides();
    f.parameters = {{param::kAngleDeg, 5}};
    auto id = Add(f);
    EXPECT_NEAR(Volume(body), frustum(40, 40 - 40 * lean, 20), 1e-2);
    ASSERT_TRUE(session.RemoveFeature(id).ok);

    f.parameters = {{param::kAngleDeg, 5}, {param::kKind, 1}, {param::kPlane, 2}, {param::kOffset, 10}};
    id = Add(f);
    EXPECT_NEAR(Volume(body), frustum(40 + 20 * lean, 40 - 20 * lean, 20), 1e-2);
    ASSERT_TRUE(session.RemoveFeature(id).ok);

    f.parameters[param::kKind] = 2;
    id = Add(f);
    EXPECT_NEAR(Volume(body), 2 * frustum(40, 40 - 20 * lean, 10), 1e-2);
    EXPECT_EQ(session.ListFaces(body).size(), 10U);
    ASSERT_TRUE(session.SetParameter(id, param::kAngle2Deg, 10).ok);
    EXPECT_NEAR(Volume(body), frustum(40, 40 - 20 * lean, 10) + frustum(40, 40 - 20 * std::tan(10 * kPi / 180), 10), 1e-2);
    EXPECT_FALSE(session.SetParameter(id, param::kOffset, 30).ok) << "the plane misses the body";
    // The top keeps its name, so later features still find it.
    FeatureNode hole = On(FeatureType::Hole, body);
    hole.targetFaceId = FaceWhere(body, [](const auto& face) { return face.normal.z > 0.9; });
    hole.parameters = {{param::kDiameter, 4}, {param::kThroughAll, 1}};
    Add(hole);
    ASSERT_TRUE(session.SetParameter(id, param::kAngleDeg, 3).ok);
    ASSERT_TRUE(session.RemoveFeature(session.ListFeatures().back().id).ok);

    // One face alone leans, and the others stay whole.
    ASSERT_TRUE(session.RemoveFeature(id).ok);
    f.targetFaceIds = {FaceWhere(body, [](const auto& face) { return face.normal.x > 0.9; })};
    Add(f);
    EXPECT_NEAR(Volume(body), 32000 - 40 * lean * 100, 1e-2);
    EXPECT_EQ(session.ListFaces(body).size(), 7U);
}

TEST_F(BodyFeaturesTest, AlignPutsFacesTogether) {
    const auto still = Box(20, 20, 10);
    const auto moving = Box(10, 10, 5, {100, 50, 30});
    FeatureNode f = On(FeatureType::AlignBody, moving);
    f.targetFaceId = FaceWhere(moving, [](const auto& face) { return face.normal.x > 0.9; });
    f.toolBodyId = still;
    f.toolFaceId = FaceWhere(still, [](const auto& face) { return face.normal.z > 0.9; });
    const auto id = Add(f);
    auto box = session.GetBodyBoundingBox(moving).value;
    EXPECT_NEAR(box.min.z, 10, 1e-6);
    EXPECT_NEAR(box.max.z, 20, 1e-6);
    EXPECT_NEAR(0.5 * (box.min.x + box.max.x), 10, 1e-6);
    EXPECT_NEAR(0.5 * (box.min.y + box.max.y), 10, 1e-6);
    ASSERT_TRUE(session.SetParameter(id, param::kFlipped, 1).ok);
    EXPECT_NEAR(session.GetBodyBoundingBox(moving).value.max.z, 10, 1e-6);
    ASSERT_TRUE(session.SetParameter(id, param::kOffset, 3).ok);
    EXPECT_NEAR(session.GetBodyBoundingBox(moving).value.max.z, 13, 1e-6);
    const auto before = session.GetBodyBoundingBox(moving).value;
    ASSERT_TRUE(session.SetParameter(id, param::kAngleDeg, 90).ok);
    box = session.GetBodyBoundingBox(moving).value;
    EXPECT_NEAR(box.max.x - box.min.x, before.max.y - before.min.y, 1e-6);
    EXPECT_NEAR(Volume(moving), 500, 1e-6);

    // A pin goes into a hole.
    AddHole(still, {5, 5}, 4);
    FeatureNode rod;
    rod.type = FeatureType::Cylinder;
    rod.origin = {60, 0, 0};
    rod.direction = {1, 0, 0};
    rod.parameters = {{param::kRadius, 2}, {param::kHeight, 10}};
    const auto pin = BodyOf(Add(rod));
    const auto isRound = [](const auto& face) { return face.surfaceType == kernel::FaceSurfaceType::Cylinder; };
    f.targetBodyId = pin;
    f.targetFaceId = FaceWhere(pin, isRound);
    f.toolFaceId = FaceWhere(still, isRound);
    Add(f);
    box = session.GetBodyBoundingBox(pin).value;
    EXPECT_NEAR(box.min.x, 3, 1e-3);
    EXPECT_NEAR(box.max.y, 7, 1e-3);
    EXPECT_NEAR(box.max.z, 10, 1e-3);
    f.targetBodyId = still;
    Fails(f);
}

TEST_F(BodyFeaturesTest, FilletsVaryAndTakeWholeFaces) {
    const auto body = Box(40, 40, 10);
    FeatureNode f = On(FeatureType::Fillet, body);
    f.targetEdgeIds = {EdgeAt(body, {20, 0, 10})};
    f.parameters = {{param::kRadius, 2}, {param::kRadius2, 4}};
    const auto id = Add(f);
    // The cut away part has the area (1 - pi/4) r^2, with r running from 2 to 4.
    EXPECT_NEAR(Volume(body), 16000 - (1 - kPi / 4) * 40 * (4 + 8 + 16) / 3.0, 1.0);
    const auto endArea = [&] {
        const auto end = FaceWhere(body, [](const auto& face) { return face.normal.x > 0.9; });
        for (const auto& face : session.ListFaces(body)) {
            if (face.id == end) {
                return face.info.area;
            }
        }
        return 0.0;
    };
    const double before = endArea();
    ASSERT_TRUE(session.SetParameter(id, param::kFlipped, 1).ok);
    EXPECT_NEAR(std::abs(endArea() - before), (1 - kPi / 4) * (16 - 4), 1e-3);

    const auto other = Box(40, 40, 10, {100, 0, 0});
    FeatureNode around = On(FeatureType::Chamfer, other);
    around.targetFaceIds = {FaceWhere(other, [](const auto& face) { return face.normal.z > 0.9; })};
    around.parameters = {{param::kDistance, 1}};
    Add(around);
    // A frustum on top: 38 x 38 up to 40 x 40.
    EXPECT_NEAR(Volume(other), 14400 + (1600 + 1444 + 1520) / 3.0, 1e-6);
}

TEST_F(BodyFeaturesTest, ChamfersTakeTwoSizesOrAnAngle) {
    const auto body = Box(40, 40, 10);
    FeatureNode f = On(FeatureType::Chamfer, body);
    f.targetEdgeIds = {EdgeAt(body, {20, 0, 10})};
    f.parameters = {{param::kDistance, 2}, {param::kDistance2, 5}};
    const auto id = Add(f);
    EXPECT_NEAR(Volume(body), 16000 - 200, 1e-6);
    const double x = session.GetBodyBoundingBox(body).value.max.x;
    EXPECT_NEAR(x, 40, 1e-5);
    ASSERT_TRUE(session.SetParameter(id, param::kDistance2, 0).ok);
    ASSERT_TRUE(session.SetParameter(id, param::kAngleDeg, 30).ok);
    EXPECT_NEAR(Volume(body), 16000 - 40 * 0.5 * 2 * 2 * std::tan(kPi / 6), 1e-6);
    EXPECT_FALSE(session.SetParameter(id, param::kAngleDeg, 95).ok);
}

TEST_F(BodyFeaturesTest, CombineJoinsCutsAndIntersects) {
    const auto a = Box(20, 20, 10);
    const auto b = Box(20, 20, 10, {10, 0, 0});
    const auto c = Box(20, 20, 10, {0, 10, 0});
    FeatureNode f = On(FeatureType::CombineBodies, a);
    f.toolBodyIds = {b, c};
    f.parameters = {{param::kKeepTools, 1}};
    ASSERT_TRUE(session.AddFeature(f).ok);
    EXPECT_EQ(session.ListBodies().size(), 3U);
    ASSERT_TRUE(session.Undo().ok);
    f.parameters.clear();
    f.booleanOp = BooleanOp::Cut;
    ASSERT_TRUE(session.AddFeature(f).ok);
    EXPECT_NEAR(Volume(a), 1000, 1e-6);
    EXPECT_EQ(session.ListBodies().size(), 1U);
    ASSERT_TRUE(session.Undo().ok);
    f.booleanOp = BooleanOp::Fuse;
    ASSERT_TRUE(session.AddFeature(f).ok);
    EXPECT_NEAR(Volume(a), 8000, 1e-6);
    const auto farBox = Box(1, 1, 1, {500, 0, 0});
    f.toolBodyIds = {farBox};
    Fails(f);
    f.toolBodyIds = {a};
    Fails(f);
}

TEST_F(BodyFeaturesTest, ARingWithoutAHoleHasItsRealVolume) {
    // A circle that touches the axis it turns around. Measured as a spline, its face gave a quarter too much.
    const auto body = Box(13.5, 16.5, 12.5, {-4.5, -1, -10});
    FeatureNode ring = From(FeatureType::RevolveSketch, Sketch(Drawing().Circle({-2.5, -7}, 7), StandardPlane::XY, 9.5), body);
    ring.parameters = {{param::kAngleDeg, 360}, {param::kAxisLine, kSketchAxisU}};
    Add(ring);
    const auto text = kernel::KernelAdapter::SerializeBrep(session.GetBodyShape(body).value);
    ASSERT_TRUE(text) << text.error;
    EXPECT_NEAR(Volume(body), kernel::KernelAdapter::ComputeVolume(kernel::KernelAdapter::DeserializeBrep(text.value).value).value, 0.5);
    EXPECT_NEAR(Volume(body), 9090.7, 0.5);
}

TEST_F(BodyFeaturesTest, ADraftThatTheLibraryCannotMakeIsRefused) {
    // The library used a face that it did not find, which closed the program.
    const auto drilled = Box(20, 20, 20);
    AddHole(drilled, {10, 10});
    FeatureNode round;
    round.type = FeatureType::Cylinder;
    round.parameters = {{param::kRadius, 7.5}, {param::kHeight, 7.5}};
    const auto cylinder = BodyOf(Add(round));
    const auto draft = [&](const std::string& body, const std::string& face, StandardAxis axis) {
        FeatureNode f = On(FeatureType::Draft, body);
        f.targetFaceIds = {face};
        f.parameters = {{param::kAngleDeg, 5}, {param::kAxis, static_cast<double>(axis)}};
        if (const auto done = session.AddFeature(f); done.ok) {
            EXPECT_TRUE(session.ValidateBody(body).isValid);
            ASSERT_TRUE(session.Undo().ok);
        } else {
            EXPECT_FALSE(done.error.empty());
        }
    };
    for (const auto& body : {drilled, cylinder}) {
        for (const auto& face : session.ListFaces(body)) {
            for (const auto axis : {StandardAxis::X, StandardAxis::Y, StandardAxis::Z}) {
                draft(body, face.id, axis);
            }
        }
    }
}

TEST_F(BodyFeaturesTest, SplitMakesTwoBodiesOrTrims) {
    const auto body = Box(40, 40, 10);
    const auto top = FaceWhere(body, [](const auto& f) { return f.normal.z > 0.9; });
    FeatureNode f = On(FeatureType::SplitBody, body);
    f.parameters = {{param::kPlane, static_cast<double>(StandardPlane::XY)}, {param::kOffset, 7}};
    const auto id = Add(f);
    ASSERT_EQ(session.ListBodies().size(), 2U);
    EXPECT_NEAR(Volume(body), 4800, 1e-6);
    EXPECT_NEAR(Volume(BodyOf(id)), 11200, 1e-6);
    EXPECT_TRUE(session.ResolveFaceIndex(body, top)) << "the top face keeps its ID";
    ASSERT_TRUE(session.SetParameter(id, param::kKeep, static_cast<double>(KeepSide::Back)).ok);
    EXPECT_EQ(session.ListBodies().size(), 1U);
    EXPECT_NEAR(Volume(body), 11200, 1e-6);
    EXPECT_FALSE(session.SetParameter(id, param::kOffset, 50).ok);

    FeatureNode line = From(FeatureType::SplitBody, Sketch(Drawing().Chain({{10, 10}, {20, 10}, {20, 30}}, false)), body);
    const auto split = Add(line);
    // The ends run on to the sides of the body: a corner of 20 x 30 is on one side.
    const double small = std::min(Volume(body), Volume(BodyOf(split)));
    EXPECT_NEAR(small, 20 * 30 * 7, 1e-6);
    EXPECT_NEAR(Volume(body) + Volume(BodyOf(split)), 11200, 1e-6);
}

TEST_F(BodyFeaturesTest, MoveAndScaleKeepTheFaces) {
    const auto body = Box(10, 20, 30);
    const auto top = FaceWhere(body, [](const auto& f) { return f.normal.z > 0.9; });
    FeatureNode move = On(FeatureType::MoveBody, body);
    move.parameters = {{param::kDx, 5}, {param::kAxis, static_cast<double>(StandardAxis::Z)}, {param::kAngleDeg, 90}};
    Add(move);
    const auto box = session.GetBodyBoundingBox(body).value;
    EXPECT_NEAR(box.min.x, -15, 1e-5);
    EXPECT_NEAR(box.max.y, 10, 1e-5);
    FeatureNode scale = On(FeatureType::ScaleBody, body);
    scale.parameters = {{param::kFactor, 2}};
    const auto id = Add(scale);
    EXPECT_NEAR(Volume(body), 48000, 1e-6);
    EXPECT_TRUE(session.ResolveFaceIndex(body, top));
    EXPECT_FALSE(session.SetParameter(id, param::kFactor, 0).ok);
}

TEST_F(BodyFeaturesTest, TurnsABodyAboutAnyPoint) {
    const auto body = Box(10, 20, 30, {100, 0, 0});
    FeatureNode move = On(FeatureType::MoveBody, body);
    move.origin = {105, 10, 0};
    move.parameters = {{param::kAxis, static_cast<double>(StandardAxis::Z)}, {param::kAngleDeg, 90}};
    Add(move);
    const auto box = session.GetBodyBoundingBox(body).value;
    EXPECT_NEAR(box.min.x, 95, 1e-5);
    EXPECT_NEAR(box.max.x, 115, 1e-5);
    EXPECT_NEAR(box.min.y, 5, 1e-5);
}

TEST_F(BodyFeaturesTest, SeveralFeaturesAreOneUndoStep) {
    const auto body = Box(10, 20, 30);
    const int steps = session.OcafUndoCount();
    std::vector<FeatureNode> offsets;
    for (const double side : {1.0, -1.0}) {
        FeatureNode f = On(FeatureType::OffsetFace, body);
        f.targetFaceId = FaceWhere(body, [side](const auto& face) { return face.normal.z * side > 0.9; });
        f.parameters = {{param::kOffset, 5}};
        offsets.push_back(f);
    }
    const auto added = session.AddFeatures(offsets);
    ASSERT_TRUE(added.ok) << added.error;
    EXPECT_EQ(added.affectedFeatureIds.size(), 2u);
    EXPECT_NEAR(Volume(body), 10 * 20 * 40, 1e-6);
    EXPECT_EQ(session.OcafUndoCount(), steps + 1);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_NEAR(Volume(body), 6000, 1e-6);

    offsets.back().targetFaceId = "gone";
    EXPECT_FALSE(session.AddFeatures(offsets).ok);
    EXPECT_NEAR(Volume(body), 6000, 1e-6);
    EXPECT_EQ(session.ListFeatures().size(), 1u);
}

TEST_F(BodyFeaturesTest, PatternsRepeatFeatures) {
    const auto body = Box(40, 40, 10);
    const auto hole = AddHole(body, {5, 5});
    std::string rim;
    for (const auto& e : session.ListEdges(body)) {
        if (e.info.closed && e.info.midpoint.z > 9.9) {
            rim = e.id;
        }
    }
    FeatureNode chamfer = On(FeatureType::Chamfer, body);
    chamfer.targetEdgeIds = {rim};
    chamfer.parameters = {{param::kDistance, 1}};
    const auto bevel = Add(chamfer);
    const double one = 16000 - Volume(body);

    FeatureNode grid = On(FeatureType::PatternRectangular, body);
    grid.referenceFeatureIds = {hole, bevel};
    grid.parameters = {{param::kCountX, 3}, {param::kSpacingX, 10}, {param::kCountY, 2}, {param::kSpacingY, 20}};
    const auto id = Add(grid);
    EXPECT_NEAR(Volume(body), 16000 - 6 * one, 1e-4);

    // The copies follow the feature that they repeat.
    ASSERT_TRUE(session.SetParameter(hole, param::kDiameter, 6).ok);
    const double wide = kPi * 9 * 10 + kPi / 3 * (9 + 16 + 12) - kPi * 9;
    EXPECT_NEAR(Volume(body), 16000 - 6 * wide, 1e-4);
    EXPECT_FALSE(session.RemoveFeature(hole).ok);

    // A pattern can be repeated too.
    ASSERT_TRUE(session.SetParameter(id, param::kCountY, 1).ok);
    FeatureNode mirror = On(FeatureType::Mirror, body);
    mirror.referenceFeatureIds = {hole, bevel, id};
    FeatureNode middle;
    middle.type = FeatureType::WorkPlane;
    middle.parameters = {{param::kPlane, static_cast<double>(StandardPlane::XZ)}, {param::kOffset, 20}};
    mirror.referenceFeatureId = Add(middle);
    Add(mirror);
    EXPECT_NEAR(Volume(body), 16000 - 6 * wide, 1e-4);
}

TEST_F(BodyFeaturesTest, MirrorsRepeatFilletsAndSlots) {
    const auto across = [&](StandardPlane plane, double offset) {
        FeatureNode middle;
        middle.type = FeatureType::WorkPlane;
        middle.parameters = {{param::kPlane, static_cast<double>(plane)}, {param::kOffset, offset}};
        return Add(middle);
    };
    const double corner = 1 - kPi / 4;
    const auto body = Box(40, 40, 10);
    FeatureNode round = On(FeatureType::Fillet, body);
    round.targetEdgeIds = {EdgeAt(body, {20, 0, 10})};
    round.parameters = {{param::kRadius, 3}};
    FeatureNode mirror = On(FeatureType::Mirror, body);
    mirror.referenceFeatureIds = {Add(round)};
    mirror.referenceFeatureId = across(StandardPlane::XZ, 20);
    Add(mirror);
    EXPECT_NEAR(Volume(body), 16000 - 2 * corner * 9 * 40, 1e-2);

    // A fillet in an inner corner adds material.
    const auto base = Box(40, 40, 10, {100, 0, 0});
    FeatureNode boss = Extrude(Sketch(Drawing().Rect({105, 5}, {110, 35}), StandardPlane::XY, 10), ExtrudeExtent::Distance, base);
    boss.parameters[param::kDistance] = 5;
    mirror = On(FeatureType::Mirror, base);
    mirror.referenceFeatureIds = {Add(boss)};
    round = On(FeatureType::Fillet, base);
    round.targetEdgeIds = {EdgeAt(base, {110, 20, 10})};
    round.parameters = {{param::kRadius, 2}};
    mirror.referenceFeatureIds.push_back(Add(round));
    mirror.referenceFeatureId = across(StandardPlane::YZ, 120);
    Add(mirror);
    EXPECT_NEAR(Volume(base), 16000 + 2 * (750 + corner * 4 * 30), 1e-2);

    const auto plate = Box(60, 40, 10, {200, 0, 0});
    FeatureNode slot = On(FeatureType::Slot, plate);
    slot.targetFaceId = FaceWhere(plate, [](const auto& face) { return face.normal.z > 0.9; });
    slot.parameters = {{param::kLength, 10}, {param::kWidth, 6}, {param::kDepth, 5}, {param::kOffsetU, 12}, {param::kOffsetV, 9}};
    mirror = On(FeatureType::Mirror, plate);
    mirror.referenceFeatureIds = {Add(slot)};
    mirror.referenceFeatureId = across(StandardPlane::YZ, 230);
    Add(mirror);
    const double one = 5 * (60 + 9 * kPi);
    EXPECT_NEAR(Volume(plate), 24000 - 2 * one, 1e-2);
    FeatureNode row = On(FeatureType::PatternRectangular, plate);
    row.referenceFeatureIds = {mirror.referenceFeatureIds[0]};
    row.parameters = {{param::kCountX, 1}, {param::kCountY, 2}, {param::kSpacingY, -18}};
    if (!session.AddFeature(row).ok) {
        row.parameters[param::kSpacingY] = 18;
        Add(row);
    }
    EXPECT_NEAR(Volume(plate), 24000 - 3 * one, 1e-2);
}

TEST_F(BodyFeaturesTest, HolesAndSketchesGoOnRoundFaces) {
    FeatureNode round;
    round.type = FeatureType::Cylinder;
    round.parameters = {{param::kRadius, 20}, {param::kHeight, 40}};
    ASSERT_TRUE(session.AddFeature(round).ok);
    const auto body = session.ListBodies().back().id;
    const auto outside = FaceWhere(body, [](const auto& face) { return face.surfaceType == kernel::FaceSurfaceType::Cylinder; });
    const double whole = Volume(body);
    FeatureNode hole = On(FeatureType::Hole, body);
    hole.targetFaceId = outside;
    hole.parameters = {{param::kDiameter, 4}, {param::kDepth, 10}, {param::kAngleDeg, 90}, {param::kOffsetU, 5}};
    const auto id = Add(hole);
    // It is as deep as below the plane that touches the face, so a little of it is in the air.
    EXPECT_NEAR(whole - Volume(body), 40 * kPi - kPi * 16 / 160, 1e-2);
    std::string wall;
    for (const auto& face : session.ListFaces(body)) {
        const auto cylinder = kernel::DescribeCylinderFace(session.GetBodyShape(body).value, face.currentIndex);
        if (cylinder && std::abs(cylinder.value.radius - 2) < 1e-6) {
            wall = face.id;
            EXPECT_NEAR(std::abs(cylinder.value.axis.direction.x), 1, 1e-9);
            EXPECT_NEAR(cylinder.value.axis.origin.z, 25, 1e-6);
            EXPECT_GT(cylinder.value.axis.origin.x, 5);
        }
    }
    ASSERT_FALSE(wall.empty());
    ASSERT_TRUE(session.SetParameter(id, param::kThroughAll, 1).ok);
    EXPECT_GT(whole - Volume(body), 150 * kPi);

    FeatureNode sketch = On(FeatureType::Sketch, body);
    sketch.targetFaceId = outside;
    sketch.parameters = {{param::kAngleDeg, 180}};
    const auto plane = session.PlaneForSketch(sketch);
    ASSERT_TRUE(plane.ok) << plane.error;
    EXPECT_NEAR(plane.value.normal.y, 1, 1e-9);
    EXPECT_NEAR(plane.value.origin.y, 20, 1e-6);

    // Inside a hole there is no place for either.
    sketch.targetFaceId = wall;
    EXPECT_FALSE(session.PlaneForSketch(sketch));
    hole.targetFaceId = wall;
    EXPECT_FALSE(session.AddFeature(hole).ok);
}

TEST_F(BodyFeaturesTest, PatternsOfJoinedFeaturesMustTouch) {
    const auto body = Box(40, 40, 10);
    FeatureNode boss = Extrude(Sketch(Drawing().Rect({2, 2}, {6, 6}), StandardPlane::XY, 10), ExtrudeExtent::Distance, body);
    boss.parameters[param::kDistance] = 5;
    const auto id = Add(boss);
    FeatureNode row = On(FeatureType::PatternRectangular, body);
    row.referenceFeatureIds = {id};
    row.targetEdgeIds = {EdgeAt(body, {0, 20, 10})}; // Along Y instead of X
    row.parameters = {{param::kCountX, 3}, {param::kSpacingX, 15}};
    auto made = session.AddFeature(row);
    if (!made.ok) { // The edge runs the other way.
        row.parameters[param::kSpacingX] = -15;
        made = session.AddFeature(row);
    }
    ASSERT_TRUE(made.ok) << made.error;
    EXPECT_NEAR(Volume(body), 16000 + 3 * 80, 1e-6);
    double y = 0;
    for (const auto& f : session.ListFaces(body)) {
        if (f.info.normal.z > 0.9 && f.info.centroid.z > 14) {
            y = std::max(y, f.info.centroid.y);
        }
    }
    EXPECT_NEAR(y, 34, 1e-6);
    row.parameters[param::kCountX] = 4;
    Fails(row);
}

TEST_F(BodyFeaturesTest, CircularPatternTurnsAroundARoundFace) {
    const auto body = Box(40, 40, 10);
    AddHole(body, {20, 20}, 8);
    const auto small = AddHole(body, {30, 20});
    FeatureNode ring = On(FeatureType::PatternCircular, body);
    ring.referenceFeatureIds = {small};
    ring.toolBodyId = body;
    ring.toolFaceId = FaceWhere(body, [](const auto& f) {
        return f.surfaceType == kernel::FaceSurfaceType::Cylinder && std::abs(f.centroid.x - 20) < 1e-6;
    });
    ring.parameters = {{param::kCount, 6}};
    Add(ring);
    EXPECT_NEAR(Volume(body), 16000 - 160 * kPi - 6 * kHole, 1e-4);
}

TEST_F(BodyFeaturesTest, PatternsFollowSketches) {
    const auto body = Box(40, 40, 10);
    const auto hole = AddHole(body, {5, 5});
    FeatureNode points = From(FeatureType::PatternSketch, Sketch(Drawing().Mark({0, 0}).Mark({10, 0}).Mark({25, 10})), body);
    points.referenceFeatureIds = {hole};
    Add(points);
    EXPECT_NEAR(Volume(body), 16000 - 3 * kHole, 1e-4);

    FeatureNode slot = Extrude(Sketch(Drawing().Rect({1, 9}, {3, 11})), ExtrudeExtent::ThroughAll, body, BooleanOp::Cut);
    const auto cut = Add(slot);
    FeatureNode path = From(FeatureType::PatternPath, Sketch(Drawing().Chain({{2, 10}, {2, 30}, {32, 30}}, false)), body);
    path.referenceFeatureIds = {cut};
    path.parameters = {{param::kCount, 6}};
    const auto id = Add(path);
    EXPECT_NEAR(Volume(body), 16000 - 3 * kHole - 6 * 40, 1e-3);
    EXPECT_FALSE(session.SetParameter(id, param::kSpacing, 11).ok) << "the path is only 50 long";

    const auto text = SerializeDocument(session.ExportState());
    ASSERT_TRUE(text) << text.error;
    DocumentSession other;
    ASSERT_TRUE(other.LoadState(ParseDocument(text.value).value).ok);
    EXPECT_NEAR(other.GetBodyVolume(body).value, Volume(body), 1e-6);
}

TEST_F(BodyFeaturesTest, SketchesSplitFlatAndRoundFaces) {
    const auto body = Box(40, 40, 10);
    FeatureNode split = From(FeatureType::SplitFace, Sketch(Drawing().Circle({20, 20}, 6)), body);
    split.targetFaceIds = {FaceWhere(body, [](const auto& face) { return face.normal.z > 0.9; })};
    Add(split);
    double smallest = 1e9;
    for (const auto& face : session.ListFaces(body)) {
        smallest = std::min(smallest, face.info.area);
    }
    EXPECT_EQ(session.ListFaces(body).size(), 7u);
    EXPECT_NEAR(smallest, kPi * 36, 1e-3);
    EXPECT_NEAR(Volume(body), 16000, 1e-6);

    FeatureNode cylinder;
    cylinder.type = FeatureType::Cylinder;
    cylinder.parameters = {{"radius", 5}, {"height", 40}};
    const auto rod = BodyOf(Add(cylinder));
    // The short line is lengthened through the rod.
    const Vec2 a = On(StandardPlane::XZ, {-1, 0, 10});
    const Vec2 b = On(StandardPlane::XZ, {1, 0, 12});
    FeatureNode around = From(FeatureType::SplitFace, Sketch(Drawing().Chain({a, b}, false), StandardPlane::XZ), rod);
    around.targetFaceIds = {FaceWhere(rod, [](const auto& face) { return face.surfaceType == kernel::FaceSurfaceType::Cylinder; })};
    Add(around);
    EXPECT_EQ(session.ListFaces(rod).size(), 4u);
    EXPECT_NEAR(Volume(rod), kPi * 25 * 40, 1e-3);
}

} // namespace
