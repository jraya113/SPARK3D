#include "sketch_model_fixture.hpp"
#include "spark3d/document/face_edits.hpp"
#include "spark3d/document/press_pull.hpp"
#include "spark3d/kernel/edit_faces.hpp"
#include "spark3d/kernel/face_travel.hpp"
#include "spark3d/sketch/sketch_editor.hpp"

#include <algorithm>

namespace spark3d::tests {
namespace {

class PressPullTest : public SketchModelTest {
protected:
    PressPullTest() { session.SetSketchSolver(sketch::SolveConstraints); }

    /// A 40 by 30 rectangle whose first corner stays at the origin. Its width has the ID 100, its height 101.
    std::string Rectangle(const std::string& widthFormula = {}) {
        SketchData data = Drawing().Rect({0, 0}, {40, 30}).Data();
        data.points.front().fixed = true;
        const auto constrain = [&](SketchConstraintKind kind, std::vector<int> points, std::vector<int> curves, int id, double value) {
            SketchConstraint c;
            c.id = id;
            c.kind = kind;
            c.points = std::move(points);
            c.curves = std::move(curves);
            c.value = value;
            data.constraints.push_back(c);
        };
        const auto line = [&](std::size_t i) { return data.curves.at(i).id; };
        const auto point = [&](std::size_t i) { return data.points.at(i).id; };
        constrain(SketchConstraintKind::Horizontal, {}, {line(0)}, 90, 0);
        constrain(SketchConstraintKind::Vertical, {}, {line(1)}, 91, 0);
        constrain(SketchConstraintKind::Horizontal, {}, {line(2)}, 92, 0);
        constrain(SketchConstraintKind::Vertical, {}, {line(3)}, 93, 0);
        constrain(SketchConstraintKind::Distance, {point(0), point(1)}, {}, 100, 40);
        data.constraints.back().formula = widthFormula;
        constrain(SketchConstraintKind::Distance, {point(1), point(2)}, {}, 101, 30);
        data.nextId = 200;
        FeatureNode f;
        f.type = FeatureType::Sketch;
        f.sketch = std::make_shared<const SketchData>(data);
        f.parameters = {{param::kPlane, static_cast<double>(StandardPlane::XY)}};
        return Add(f);
    }
    /// The rectangle, 20 high.
    std::string Plate(ExtrudeSide side = ExtrudeSide::AlongNormal, const std::string& widthFormula = {}) {
        auto f = Extrude(Rectangle(widthFormula), ExtrudeExtent::Distance, {}, BooleanOp::Fuse, side);
        f.parameters[param::kDistance] = 20;
        extrusion = Add(f);
        return BodyOf(extrusion);
    }
    std::string FaceTo(const std::string& body, Vec3 way) {
        return FaceWhere(body, [&](const auto& f) {
            return f.surfaceType == kernel::FaceSurfaceType::Plane && f.normal.x * way.x + f.normal.y * way.y + f.normal.z * way.z > 0.999;
        });
    }
    std::string RoundFace(const std::string& body, double radius) {
        const auto shape = session.GetBodyShape(body);
        for (const auto& f : session.ListFaces(body)) {
            if (std::abs(kernel::RadiusOfFace(shape.value, f.currentIndex) - radius) < 1e-6) {
                return f.id;
            }
        }
        ADD_FAILURE() << "no such face";
        return {};
    }
    /// Pulls the face and checks what changed.
    void ExpectPull(const std::string& body, const std::string& face, double pull, const std::string& parameter, double newValue, double volume) {
        const auto target = FindPullTarget(session, body, face);
        ASSERT_TRUE(target);
        EXPECT_EQ(target->parameter, parameter);
        EXPECT_NEAR(target->ValueAfter(pull), newValue, 1e-5);
        EXPECT_NEAR(target->PullTo(newValue), pull, 1e-5);
        const auto count = session.ListFeatures().size();
        const auto before = session.ContentId();

        const auto preview = PreviewPull(session, *target, pull);
        ASSERT_TRUE(preview.ok) << preview.error;
        ASSERT_EQ(preview.value.bodies.size(), 1U);
        EXPECT_NEAR(kernel::KernelAdapter::ComputeVolume(preview.value.bodies.front().shape).value, volume, 0.01 * volume);
        ASSERT_EQ(preview.value.changes.size(), 1U);
        EXPECT_EQ(preview.value.changes.front().op, volume > Volume(body) ? BooleanOp::Fuse : BooleanOp::Cut);
        EXPECT_EQ(session.ContentId(), before) << "a preview changes nothing";

        const auto done = PullFace(session, *target, pull);
        ASSERT_TRUE(done.ok) << done.error;
        EXPECT_NEAR(Volume(body), volume, 1e-3 * volume);
        EXPECT_EQ(session.ListFeatures().size(), count) << "no new step in the history";
        EXPECT_TRUE(session.ValidateBody(body).isValid);
        ASSERT_TRUE(session.Undo().ok);
        EXPECT_EQ(session.ContentId(), before) << "one undo step";
    }

    std::string extrusion;
};

TEST_F(PressPullTest, EndOfAnExtrusionChangesItsDistance) {
    const auto body = Plate();
    ExpectPull(body, FaceTo(body, {0, 0, 1}), 5, param::kDistance, 25, 40 * 30 * 25);
    ExpectPull(body, FaceTo(body, {0, 0, 1}), -5, param::kDistance, 15, 40 * 30 * 15);
    EXPECT_FALSE(FindPullTarget(session, body, FaceTo(body, {0, 0, -1}))) << "it lies in the sketch";
}

TEST_F(PressPullTest, BothSidesGrowTogether) {
    const auto body = Plate(ExtrudeSide::BothSides);
    ExpectPull(body, FaceTo(body, {0, 0, -1}), 5, param::kDistance, 30, 40 * 30 * 30);
}

TEST_F(PressPullTest, SideChangesTheDimensionInTheSketch) {
    const auto body = Plate();
    ExpectPull(body, FaceTo(body, {1, 0, 0}), 10, "dimension:100", 50, 50 * 30 * 20);
    ExpectPull(body, FaceTo(body, {0, 1, 0}), -10, "dimension:101", 20, 40 * 20 * 20);
    EXPECT_FALSE(FindPullTarget(session, body, FaceTo(body, {-1, 0, 0}))) << "it is held at the origin";
}

TEST_F(PressPullTest, FormulaStays) {
    ASSERT_TRUE(session.SetGlobalParameter("half", "20").ok);
    const auto body = Plate(ExtrudeSide::AlongNormal, "half * 2");
    const auto target = FindPullTarget(session, body, FaceTo(body, {1, 0, 0}));
    ASSERT_TRUE(target);
    ASSERT_TRUE(PullFace(session, *target, -2.5).ok);
    EXPECT_NEAR(Volume(body), 37.5 * 30 * 20, 1e-3);
    ASSERT_TRUE(session.SetGlobalParameter("half", "30").ok);
    EXPECT_NEAR(Volume(body), 57.5 * 30 * 20, 1e-3) << "the width still follows the parameter";
}

TEST_F(PressPullTest, WallOfAHoleChangesItsDiameter) {
    const auto body = Plate();
    FeatureNode hole;
    hole.type = FeatureType::Hole;
    hole.targetBodyId = body;
    hole.targetFaceId = FaceTo(body, {0, 0, 1});
    hole.parameters = {{param::kDiameter, 10}, {param::kDepth, 8}};
    const auto id = Add(hole);
    const auto block = 40 * 30 * 20.0;
    ExpectPull(body, RoundFace(body, 5), -1, param::kDiameter, 12, block - kPi * 36 * 8);
    ExpectPull(body, FaceTo(body, {0, 0, 1}), 5, param::kDistance, 25, 40 * 30 * 25 - kPi * 25 * 8);

    auto tapped = *session.GetFeature(id);
    tapped.parameters[param::kTapped] = 1;
    tapped.parameters[param::kPitch] = 1.5;
    ASSERT_TRUE(session.UpdateFeature(tapped).ok);
    const auto wall = FaceWhere(body, [](const auto& f) { return f.surfaceType == kernel::FaceSurfaceType::Cylinder; });
    EXPECT_FALSE(FindPullTarget(session, body, wall)) << "threads have standard sizes";
}

TEST_F(PressPullTest, RoundedAndBeveledEdges) {
    const auto body = Plate();
    const auto edges = session.ListEdges(body);
    const auto upright = std::ranges::find_if(edges, [](const auto& e) { return std::abs(e.info.start.z - e.info.end.z) > 19; });
    ASSERT_NE(upright, edges.end());
    FeatureNode fillet;
    fillet.type = FeatureType::Fillet;
    fillet.targetBodyId = body;
    fillet.targetEdgeIds = {upright->id};
    fillet.parameters = {{param::kRadius, 4}};
    Add(fillet);
    const double outwards = std::sqrt(2.0) - 1;
    ExpectPull(body, RoundFace(body, 4), outwards, param::kRadius, 3, 40 * 30 * 20 - (1 - kPi / 4) * 9 * 20);
}

TEST_F(PressPullTest, FaceThatWasMovedIsMovedFurther) {
    const auto body = Box(40, 30, 20);
    FeatureNode direct;
    direct.type = FeatureType::EditFaces;
    direct.targetBodyId = body;
    direct.targetFaceIds = {FaceTo(body, {0, 0, 1})};
    direct.parameters = {{param::kKind, static_cast<double>(FaceEdit::Offset)}, {param::kOffset, 5}};
    Add(direct);
    ExpectPull(body, FaceTo(body, {0, 0, 1}), -10, param::kOffset, -5, 40 * 30 * 15);
    ExpectPull(body, FaceTo(body, {1, 0, 0}), 10, param::kDx, 50, 50 * 30 * 25);
}

TEST_F(PressPullTest, DimensionThatShiftsTheWholeShapeIsNoAnswer) {
    // The rectangle is 10 away from a fixed point, and 40 wide.
    SketchData data = Drawing().Mark({0, 0}).Rect({10, 0}, {50, 30}).Data();
    data.points.front().fixed = true;
    const auto add = [&](SketchConstraintKind kind, std::vector<int> points, std::vector<int> curves, int id, double value) {
        SketchConstraint c;
        c.id = id;
        c.kind = kind;
        c.points = std::move(points);
        c.curves = std::move(curves);
        c.value = value;
        data.constraints.push_back(c);
    };
    const auto p = [&](std::size_t i) { return data.points.at(i).id; };
    add(SketchConstraintKind::Horizontal, {p(0), p(1)}, {}, 89, 0);
    add(SketchConstraintKind::Horizontal, {}, {data.curves.at(0).id}, 90, 0);
    add(SketchConstraintKind::Vertical, {}, {data.curves.at(1).id}, 91, 0);
    add(SketchConstraintKind::Horizontal, {}, {data.curves.at(2).id}, 92, 0);
    add(SketchConstraintKind::Vertical, {}, {data.curves.at(3).id}, 93, 0);
    add(SketchConstraintKind::HorizontalDistance, {p(0), p(1)}, {}, 99, 10);
    add(SketchConstraintKind::HorizontalDistance, {p(1), p(2)}, {}, 100, 40);
    add(SketchConstraintKind::VerticalDistance, {p(2), p(3)}, {}, 101, 30);
    data.nextId = 200;
    FeatureNode f;
    f.type = FeatureType::Sketch;
    f.sketch = std::make_shared<const SketchData>(data);
    f.parameters = {{param::kPlane, static_cast<double>(StandardPlane::XY)}};
    auto solid = Extrude(Add(f), ExtrudeExtent::Distance);
    solid.parameters[param::kDistance] = 20;
    const auto body = BodyOf(Add(solid));
    ExpectPull(body, FaceTo(body, {1, 0, 0}), 10, "dimension:100", 50, 50 * 30 * 20);
    EXPECT_FALSE(FindPullTarget(session, body, FaceTo(body, {-1, 0, 0})));
}

TEST_F(PressPullTest, RefusesWhatCannotBe) {
    const auto body = Plate();
    const auto target = FindPullTarget(session, body, FaceTo(body, {0, 0, 1}));
    ASSERT_TRUE(target);
    const auto before = session.ContentId();
    EXPECT_FALSE(PreviewPull(session, *target, -20).ok);
    EXPECT_FALSE(PullFace(session, *target, -30).ok);
    EXPECT_EQ(session.ContentId(), before);
    ASSERT_TRUE(session.RemoveFeature(extrusion, true).ok);
    EXPECT_FALSE(PullFace(session, *target, 1).ok) << "the feature is gone";
    EXPECT_FALSE(FindPullTarget(session, body, "body_1/face/0"));
}

TEST(FaceTravelTest, ChangeHasBothParts) {
    const auto a = kernel::KernelAdapter::MakeBox(10, 10, 10).value;
    const auto b = kernel::KernelAdapter::MakeBox(20, 5, 10).value;
    const auto change = kernel::ChangeBetween(a, b);
    ASSERT_TRUE(change.ok) << change.error;
    EXPECT_NEAR(kernel::KernelAdapter::ComputeVolume(change.value.added).value, 500, 1e-6);
    EXPECT_NEAR(kernel::KernelAdapter::ComputeVolume(change.value.removed).value, 500, 1e-6);
    EXPECT_FALSE(kernel::ChangeBetween(a, a).ok);
}

} // namespace
} // namespace spark3d::tests
