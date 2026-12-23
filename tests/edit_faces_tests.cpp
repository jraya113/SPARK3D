#include "sketch_model_fixture.hpp"
#include "spark3d/document/face_edits.hpp"
#include "spark3d/kernel/edit_faces.hpp"

#include <algorithm>

namespace spark3d::tests {
namespace {

using kernel::FaceMotion;
using kernel::FaceSurfaceType;
using kernel::KernelAdapter;
using kernel::Shape;

double VolumeOf(const Shape& s) { return KernelAdapter::ComputeVolume(s).value; }
Shape Block() { return KernelAdapter::MakeBox(60, 40, 20).value; }
Shape Rod(double r, double height, Vec3 at, Vec3 way = {0, 0, 1}) { return KernelAdapter::MakeCylinder(r, height, {at, way}).value; }
Shape Cut(const Shape& a, const Shape& b) { return KernelAdapter::Boolean(a, b, BooleanOp::Cut).value; }
Shape Joined(const Shape& a, const Shape& b) { return KernelAdapter::Boolean(a, b, BooleanOp::Fuse).value; }
Shape WithHole(double x, double r) { return Cut(Block(), Rod(r, 40, {x, 20, -10})); }

int Flat(const Shape& s, Vec3 n) {
    for (const auto& f : KernelAdapter::EnumerateFaces(s)) {
        if (f.surfaceType == FaceSurfaceType::Plane && f.normal.x * n.x + f.normal.y * n.y + f.normal.z * n.z > 0.999) {
            return f.index;
        }
    }
    return -1;
}
int Round(const Shape& s, double r) {
    for (const auto& f : KernelAdapter::EnumerateFaces(s)) {
        if (std::abs(kernel::RadiusOfFace(s, f.index) - r) < 1e-6) {
            return f.index;
        }
    }
    return -1;
}
std::vector<int> Rims(const Shape& s, double above) {
    std::vector<int> out;
    for (const auto& e : KernelAdapter::EnumerateEdges(s)) {
        if (e.closed && e.midpoint.z > above) {
            out.push_back(e.index);
        }
    }
    return out;
}
FaceMotion Shifted(int face, Vec3 by) {
    FaceMotion m;
    m.face = face;
    m.shift = by;
    return m;
}
FaceMotion Offset(int face, double by) {
    FaceMotion m;
    m.face = face;
    m.offset = by;
    return m;
}
void ExpectVolume(const Shape& body, FaceMotion motion, double volume) {
    kernel::TopologyHistory history;
    const auto out = kernel::MoveFaces(body, std::vector{motion}, &history);
    ASSERT_TRUE(out.ok) << out.error;
    EXPECT_NEAR(VolumeOf(out.value), volume, volume * 1e-5);
    EXPECT_EQ(history.faces.size(), KernelAdapter::EnumerateFaces(body).size()) << "every face keeps its name";
}

TEST(EditFacesTest, FlatFacesMoveAndTurn) {
    const auto box = Block();
    ExpectVolume(box, Shifted(Flat(box, {0, 0, 1}), {0, 0, 5}), 60 * 40 * 25);
    FaceMotion turn;
    turn.face = Flat(box, {0, 0, 1});
    turn.axis = {{0, 20, 20}, {0, 1, 0}};
    turn.angleDegrees = 10;
    ExpectVolume(box, turn, 48000 - 60 * 40 * 30 * std::tan(10 * kPi / 180));
    EXPECT_FALSE(kernel::MoveFaces(box, std::vector{Shifted(turn.face, {0, 0, -25})}).ok) << "nothing would be left";
}

TEST(EditFacesTest, FilletsGoAlong) {
    const auto rounded = [](double height) {
        const auto box = KernelAdapter::MakeBox(60, 40, height).value;
        std::vector<int> all;
        for (const auto& e : KernelAdapter::EnumerateEdges(box)) {
            all.push_back(e.index);
        }
        return KernelAdapter::FilletEdges(box, all, 3).value;
    };
    const auto body = rounded(20);
    ExpectVolume(body, Offset(Flat(body, {0, 0, 1}), 5), VolumeOf(rounded(25)));
}

TEST(EditFacesTest, HolesMoveAndGrowWithTheirRims) {
    const auto hole = WithHole(20, 5);
    ExpectVolume(hole, Shifted(Round(hole, 5), {10, 3, 0}), VolumeOf(hole));
    ExpectVolume(hole, Offset(Round(hole, 5), -2), VolumeOf(WithHole(20, 7)));
    EXPECT_FALSE(kernel::MoveFaces(hole, std::vector{Shifted(Round(hole, 5), {-18, 0, 0})}).ok) << "across the side of the block";

    const auto wide = WithHole(20, 7);
    const auto filleted = KernelAdapter::FilletEdges(hole, Rims(hole, 19), 2).value;
    ExpectVolume(filleted, Offset(Round(filleted, 5), -2), VolumeOf(KernelAdapter::FilletEdges(wide, Rims(wide, 19), 2).value));
    const auto chamfered = KernelAdapter::ChamferEdges(hole, Rims(hole, 19), 2).value;
    ExpectVolume(chamfered, Offset(Round(chamfered, 5), -2), VolumeOf(KernelAdapter::ChamferEdges(wide, Rims(wide, 19), 2).value));

    const auto across = Rod(3, 80, {20, -10, 10}, {0, 1, 0});
    const auto crossing = Cut(hole, across);
    ExpectVolume(crossing, Shifted(Round(crossing, 5), {1, 0, 0}), VolumeOf(Cut(WithHole(21, 5), across)));
}

TEST(EditFacesTest, BossesAndBallsChange) {
    const auto boss = Joined(Block(), Rod(6, 10, {20, 20, 20}));
    ExpectVolume(boss, Offset(Round(boss, 6), 2), 48000 + 640 * kPi);
    ExpectVolume(boss, Shifted(Round(boss, 6), {8, 4, 0}), VolumeOf(boss));
    const auto hollow = Cut(Block(), KernelAdapter::MakeSphere(6, {30, 20, 20}).value);
    ExpectVolume(hollow, Offset(Round(hollow, 6), -1), VolumeOf(Cut(Block(), KernelAdapter::MakeSphere(7, {30, 20, 20}).value)));
    EXPECT_TRUE(kernel::IsHollowFace(hollow, Round(hollow, 6)));
    EXPECT_FALSE(kernel::IsHollowFace(boss, Round(boss, 6)));
}

TEST(EditFacesTest, RelatedFacesAreFound) {
    auto slot = Cut(Block(), KernelAdapter::MakeBox(20, 10, 40, {20, 15, -10}).value);
    slot = Cut(Cut(slot, Rod(5, 40, {20, 20, -10})), Rod(5, 40, {40, 20, 30}, {0, 0, -1})); // Each seam lies where the slot is.
    const std::vector end{Round(slot, 5)};
    EXPECT_EQ(kernel::FacesRelatedTo(slot, end, kernel::kSmoothTo).size(), 4U);
    EXPECT_EQ(kernel::FacesRelatedTo(slot, end, kernel::kSameRadius).size(), 2U);
    EXPECT_EQ(kernel::FacesRelatedTo(slot, end, kernel::kSameAxis).size(), 1U);
    const std::vector top{Flat(slot, {0, 0, 1})};
    EXPECT_EQ(kernel::FacesRelatedTo(slot, top, kernel::kParallelTo).size(), 2U);
    kernel::Plane3 middle;
    middle.origin = {30, 0, 0};
    middle.normal = {1, 0, 0};
    ASSERT_EQ(kernel::MirroredFaces(slot, end, middle).size(), 1U);
}

class FaceEditTest : public SketchModelTest {
protected:
    std::string Block() { return Box(60, 40, 20); }
    void Drill(const std::string& body, double x, double r) {
        FeatureNode f;
        f.type = FeatureType::Cylinder;
        f.origin = {x, 20, -10};
        f.parameters = {{"radius", r}, {"height", 40}};
        FeatureNode cut;
        cut.type = FeatureType::CombineBodies;
        cut.targetBodyId = body;
        cut.toolBodyIds = {session.GetFeature(Add(f))->outputBodyId};
        cut.booleanOp = BooleanOp::Cut;
        Add(cut);
    }
    std::string Top(const std::string& body) {
        return FaceWhere(body, [](const auto& f) { return f.normal.z > 0.99; });
    }
    std::string Wall(const std::string& body, double x) {
        return FaceWhere(body, [x](const auto& f) { return f.surfaceType == FaceSurfaceType::Cylinder && std::abs(f.centroid.x - x) < 6; });
    }
    static FeatureNode Edit(const std::string& body, std::vector<std::string> faces, FaceEdit kind, std::map<std::string, double> values) {
        FeatureNode f;
        f.type = FeatureType::EditFaces;
        f.targetBodyId = body;
        f.targetFaceIds = std::move(faces);
        for (const auto& [name, value] : values) {
            f.parameters[name] = value;
        }
        f.parameters[param::kKind] = static_cast<double>(kind);
        return f;
    }
};

TEST_F(FaceEditTest, HolesOfTheSameSizeGetAnotherDiameter) {
    const auto body = Block();
    Drill(body, 15, 5);
    Drill(body, 45, 5);
    const auto edit = Edit(body, {Wall(body, 15)}, FaceEdit::Diameter, {{param::kDiameter, 14}, {param::kFollowSize, 1}});
    EXPECT_EQ(FacesOfEdit(session, edit).value.size(), 2U);
    Add(edit);
    EXPECT_NEAR(Volume(body), 48000 - 2 * 49 * 20 * kPi, 1.0);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_NEAR(Volume(body), 48000 - 2 * 25 * 20 * kPi, 1.0);
}

TEST_F(FaceEditTest, TheMirroredHoleGoesTheOtherWay) {
    const auto body = Block();
    Drill(body, 15, 5);
    Drill(body, 45, 5);
    Add(Edit(body, {Wall(body, 15)}, FaceEdit::Move, {{param::kDx, -4}, {param::kMirrored, 1}}));
    std::vector<double> places;
    for (const auto& f : session.ListFaces(body)) {
        if (f.info.surfaceType == FaceSurfaceType::Cylinder) {
            places.push_back(f.info.centroid.x);
        }
    }
    std::sort(places.begin(), places.end());
    ASSERT_EQ(places.size(), 2U);
    EXPECT_NEAR(places[0], 11, 1e-3);
    EXPECT_NEAR(places[1], 49, 1e-3);
    EXPECT_NE(Fails(Edit(body, {Top(body)}, FaceEdit::Move, {{param::kDz, 1}, {param::kMirrored, 1}})).find("no mirror image"), std::string::npos);
}

TEST_F(FaceEditTest, AFilletGetsAnotherRadius) {
    const auto body = Block();
    FeatureNode round;
    round.type = FeatureType::Fillet;
    round.targetBodyId = body;
    for (const auto& e : session.ListEdges(body)) {
        if (e.info.midpoint.z > 19.9) {
            round.targetEdgeIds.push_back(e.id);
        }
    }
    round.parameters = {{"radius", 3}};
    const auto fillet = Add(round);
    const double small = Volume(body);
    const auto face = FaceWhere(body, [](const auto& f) { return f.surfaceType == FaceSurfaceType::Cylinder; });
    Add(Edit(body, {face}, FaceEdit::Diameter, {{param::kDiameter, 10}, {param::kFollowSmooth, 0}, {param::kFollowSize, 1}}));
    const double large = Volume(body);
    ASSERT_TRUE(session.Undo().ok);
    auto same = *session.GetFeature(fillet);
    same.parameters["radius"] = 5;
    ASSERT_TRUE(session.UpdateFeature(same).ok);
    EXPECT_NEAR(large, Volume(body), 0.5);
    EXPECT_LT(large, small);
}

TEST_F(FaceEditTest, FacesAlignTurnAndCopy) {
    const auto body = Block();
    const auto other = Box(10, 10, 27, {100, 0, 0});
    auto align = Edit(body, {Top(body)}, FaceEdit::Align, {});
    EXPECT_NE(Fails(align).find("align with"), std::string::npos);
    align.toolBodyId = other;
    align.toolFaceId = Top(other);
    const auto step = Add(align);
    EXPECT_NEAR(Volume(body), 60 * 40 * 27, 1e-3);
    auto further = *session.GetFeature(step);
    further.parameters[param::kOffset] = 3;
    ASSERT_TRUE(session.UpdateFeature(further).ok);
    EXPECT_NEAR(Volume(body), 60 * 40 * 30, 1e-3);

    Add(Edit(body, {Top(body)}, FaceEdit::Turn, {{param::kAxis, 1}, {param::kAngleDeg, 5}}));
    EXPECT_GT(std::abs(Volume(body) - 72000), 100.0);

    const auto plate = Box(60, 40, 20, {0, 100, 0});
    FeatureNode rod;
    rod.type = FeatureType::Cylinder;
    rod.origin = {10, 120, -5};
    rod.parameters = {{"radius", 4}, {"height", 30}};
    FeatureNode cut;
    cut.type = FeatureType::CombineBodies;
    cut.targetBodyId = plate;
    cut.toolBodyIds = {session.GetFeature(Add(rod))->outputBodyId};
    cut.booleanOp = BooleanOp::Cut;
    Add(cut);
    Add(Edit(plate, {Wall(plate, 10)}, FaceEdit::Copy, {{param::kDx, 15}, {param::kCount, 2}}));
    EXPECT_NEAR(Volume(plate), 48000 - 3 * 16 * 20 * kPi, 1.0);
}

TEST_F(FaceEditTest, AFlatFaceStillGrowsIntoOthers) {
    // Up past the top of the step beside it, which the faces alone can't do.
    const auto body = Block();
    const auto step = Box(20, 40, 10, {0, 0, 20});
    FeatureNode join;
    join.type = FeatureType::CombineBodies;
    join.targetBodyId = body;
    join.toolBodyIds = {step};
    join.booleanOp = BooleanOp::Fuse;
    Add(join);
    const auto low = FaceWhere(body, [](const auto& f) { return f.normal.z > 0.99 && f.centroid.z < 21; });
    Add(Edit(body, {low}, FaceEdit::Offset, {{param::kOffset, 15}}));
    EXPECT_NEAR(Volume(body), 48000 + 8000 + 40 * 40 * 15, 1.0);
}

} // namespace
} // namespace spark3d::tests
