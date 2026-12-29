#include "sketch_model_fixture.hpp"
#include "spark3d/document/bar_cuts.hpp"
#include "spark3d/document/cut_list.hpp"
#include "spark3d/document/space_sketch.hpp"
#include "spark3d/generators/frames.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <memory>
#include <string>
#include <vector>

namespace {

using namespace spark3d;
using namespace spark3d::tests;
using namespace spark3d::generators;
using kernel::BooleanOp;
using kernel::KernelAdapter;
using kernel::Shape;
using kernel::Vec3;

double VolumeOf(const Shape& shape) {
    const auto volume = KernelAdapter::ComputeVolume(shape);
    EXPECT_TRUE(volume) << volume.error;
    return volume.value;
}
double Shared(const Shape& a, const Shape& b) {
    const auto common = KernelAdapter::Boolean(a, b, BooleanOp::Common);
    return common ? VolumeOf(common.value) : 0.0; // Fails when nothing is left
}

FrameSpec Spec(ProfileFamily family, const std::string& name, FrameCorner corner = FrameCorner::Miter) {
    FrameSpec spec;
    spec.family = family;
    spec.corner = corner;
    for (const auto& size : ProfileSizes(family)) {
        if (size.name == name) {
            spec.size = size;
        }
    }
    EXPECT_GT(spec.size.width, 0.0) << name;
    return spec;
}

/// A closed rectangle on the ground.
std::vector<FrameLine> Rectangle(double x, double y) {
    return {{{0, 0, 0}, {x, 0, 0}}, {{x, 0, 0}, {x, y, 0}}, {{x, y, 0}, {0, y, 0}}, {{0, y, 0}, {0, 0, 0}}};
}

std::vector<FrameMember> Make(const std::vector<FrameLine>& lines, const FrameSpec& spec) {
    const auto made = MakeFrame(lines, spec);
    EXPECT_TRUE(made) << made.error;
    for (const auto& member : made.value) {
        const auto report = KernelAdapter::Validate(member.shape);
        EXPECT_TRUE(report.isValid);
        EXPECT_EQ(report.solidCount, 1);
    }
    for (std::size_t i = 0; i < made.value.size(); ++i) {
        for (std::size_t k = i + 1; k < made.value.size(); ++k) {
            EXPECT_LT(Shared(made.value[i].shape, made.value[k].shape), 1.0e-3) << i << " and " << k;
        }
    }
    return made.value;
}

TEST(ProfileTest, EverySectionIsASolidWithItsArea) {
    for (int f = 0; f < kProfileFamilies; ++f) {
        const auto family = static_cast<ProfileFamily>(f);
        EXPECT_FALSE(ProfileFamilyName(family).empty());
        ASSERT_FALSE(ProfileSizes(family).empty());
        for (const auto& size : ProfileSizes(family)) {
            FrameSpec spec;
            spec.family = family;
            spec.size = size;
            const auto bar = MakeFrame({{{0, 0, 0}, {10, 0, 0}}}, spec);
            ASSERT_TRUE(bar) << size.name << ": " << bar.error;
            EXPECT_TRUE(KernelAdapter::Validate(bar.value[0].shape).isValid) << size.name;
            const double area = SectionArea(family, size);
            EXPECT_NEAR(VolumeOf(bar.value[0].shape) / 10.0, area, 1.0e-6 * area) << size.name;
            const auto box = KernelAdapter::ComputeBoundingBox(bar.value[0].shape);
            EXPECT_NEAR(box.value.SizeY(), size.width, 1.0e-3) << size.name;
            EXPECT_NEAR(box.value.SizeZ(), size.height, 1.0e-3) << size.name;
        }
    }
}

TEST(ProfileTest, AreasMatchTheTablesOfTheStandards) {
    const auto area = [](ProfileFamily family, const std::string& name) {
        return SectionArea(family, Spec(family, name).size) / 100.0; // cm^2
    };
    EXPECT_NEAR(area(ProfileFamily::Ipe, "IPE 100"), 10.3, 0.05);
    // Sloped flanges and round toes
    EXPECT_NEAR(area(ProfileFamily::Ipn, "IPN 200"), 33.4, 0.2);
    EXPECT_NEAR(area(ProfileFamily::Upn, "UPN 200"), 32.2, 0.2);
    EXPECT_NEAR(area(ProfileFamily::Upn, "UPN 400"), 91.5, 0.2);
    EXPECT_NEAR(area(ProfileFamily::Hem, "HEM 200"), 131.3, 0.1);
    EXPECT_NEAR(area(ProfileFamily::UnequalAngle, "L 100x50x8"), 11.4, 0.1);
    EXPECT_NEAR(area(ProfileFamily::StandardBeamUs, "S12x35"), 10.2 * 6.4516, 0.7);
    EXPECT_NEAR(area(ProfileFamily::ChannelUs, "C8x11.5"), 3.37 * 6.4516, 0.2);
    EXPECT_NEAR(area(ProfileFamily::MiscChannelUs, "MC12x31"), 9.12 * 6.4516, 0.6);
    EXPECT_NEAR(area(ProfileFamily::BearingPileUs, "HP12x53"), 15.5 * 6.4516, 0.8);
    EXPECT_NEAR(area(ProfileFamily::TeeUs, "WT4x15.5"), 4.56 * 6.4516, 0.3);
    EXPECT_NEAR(area(ProfileFamily::UnequalAngleUs, "L 4 x 3 x 1/4"), 1.69 * 6.4516, 0.1);
    EXPECT_NEAR(area(ProfileFamily::PipeUs, "Pipe 2 STD"), 1.07 * 6.4516, 0.1);
    EXPECT_NEAR(area(ProfileFamily::Ipe, "IPE 300"), 53.8, 0.05);
    EXPECT_NEAR(area(ProfileFamily::Ipe, "IPE 600"), 156.0, 0.5);
    EXPECT_NEAR(area(ProfileFamily::Hea, "HEA 200"), 53.8, 0.05);
    EXPECT_NEAR(area(ProfileFamily::Heb, "HEB 200"), 78.1, 0.05);
    EXPECT_NEAR(area(ProfileFamily::Upe, "UPE 200"), 29.0, 0.05);
    EXPECT_NEAR(area(ProfileFamily::EqualAngle, "L 50x50x5"), 4.80, 0.02);
    EXPECT_NEAR(area(ProfileFamily::EqualAngle, "L 100x100x10"), 19.2, 0.05);
    EXPECT_NEAR(area(ProfileFamily::SquareTube, "SHS 100x100x5"), 18.4, 0.05);
    EXPECT_NEAR(area(ProfileFamily::RoundTube, "CHS 48.3x3.2"), 4.53, 0.01);
    EXPECT_NEAR(area(ProfileFamily::WideFlangeUs, "W8x31") / 6.4516, 9.13, 0.05);
}

TEST(FrameTest, MiteredRectangleHasTheVolumeOfItsCenterLine) {
    const auto spec = Spec(ProfileFamily::SquareTube, "SHS 40x40x3");
    const auto members = Make(Rectangle(600, 400), spec);
    ASSERT_EQ(members.size(), 4U);
    double volume = 0.0;
    for (const auto& member : members) {
        volume += VolumeOf(member.shape);
    }
    EXPECT_NEAR(volume, 2000.0 * SectionArea(spec.family, spec.size), 1.0);
    EXPECT_NEAR(members[0].length, 640.0, 1.0e-6);
    const auto facts = MeasureMember(members[0].shape, {1, 0, 0});
    EXPECT_NEAR(facts.length, 640.0, 1.0e-6);
    EXPECT_NEAR(facts.startAngle, 45.0, 1.0e-6);
    EXPECT_NEAR(facts.endAngle, 45.0, 1.0e-6);
}

TEST(FrameTest, LinesDrawnInAnyDirectionGiveTheSameFrame) {
    auto lines = Rectangle(600, 400);
    std::swap(lines[1].from, lines[1].to);
    std::swap(lines[3].from, lines[3].to);
    auto spec = Spec(ProfileFamily::Upe, "UPE 100");
    spec.alignU = 1;
    double volume = 0.0;
    for (const auto& member : Make(lines, spec)) { // The channel must face the same way all around.
        volume += VolumeOf(member.shape);
    }
    double expected = 0.0;
    for (const auto& member : Make(Rectangle(600, 400), spec)) {
        expected += VolumeOf(member.shape);
    }
    EXPECT_NEAR(volume, expected, 1.0e-3);
}

TEST(FrameTest, ButtCornersRunThroughOrStop) {
    const std::vector<FrameLine> corner{{{0, 0, 0}, {500, 0, 0}}, {{500, 0, 0}, {500, 300, 0}}};
    auto spec = Spec(ProfileFamily::SquareTube, "SHS 40x40x3", FrameCorner::FirstRuns);
    auto members = Make(corner, spec);
    EXPECT_NEAR(members[0].length, 520.0, 1.0e-6);
    EXPECT_NEAR(members[1].length, 280.0, 1.0e-6);
    spec.corner = FrameCorner::SecondRuns;
    members = Make(corner, spec);
    EXPECT_NEAR(members[0].length, 480.0, 1.0e-6);
    EXPECT_NEAR(members[1].length, 320.0, 1.0e-6);
    spec.gap = 2.0;
    members = Make(corner, spec);
    EXPECT_NEAR(members[0].length, 478.0, 1.0e-6);
    spec.corner = FrameCorner::None;
    members = MakeFrame(corner, spec).value;
    EXPECT_NEAR(members[0].length, 500.0, 1.0e-6);
}

TEST(FrameTest, PostsAndBracesStopAtTheOtherMembers) {
    // A box corner with a post, and a brace from the middle of one member to the post.
    const std::vector<FrameLine> lines{{{0, 0, 0}, {600, 0, 0}},
                                       {{600, 0, 0}, {600, 600, 0}},
                                       {{600, 0, 0}, {600, 0, 600}},
                                       {{300, 0, 0}, {600, 0, 300}, {0, 1, 0}}};
    const auto members = Make(lines, Spec(ProfileFamily::SquareTube, "SHS 40x40x3"));
    ASSERT_EQ(members.size(), 4U);
    EXPECT_NEAR(members[2].length, 580.0, 1.0e-6);
    const auto brace = MeasureMember(members[3].shape, {1, 0, 1});
    EXPECT_NEAR(brace.startAngle, 45.0, 1.0e-6);
    EXPECT_NEAR(brace.endAngle, 45.0, 1.0e-6);
}

TEST(FrameTest, RoundTubesAreMiteredAtAnyAngle) {
    const double c = std::cos(0.9);
    const double s = std::sin(0.9);
    const auto spec = Spec(ProfileFamily::RoundTube, "CHS 48.3x3.2");
    const auto members = Make({{{0, 0, 0}, {400, 0, 0}}, {{400, 0, 0}, {400 + 300 * c, 300 * s, 0}}}, spec);
    EXPECT_NEAR(MeasureMember(members[0].shape, {1, 0, 0}).length, members[0].length, 0.05);
    EXPECT_NEAR(MeasureMember(members[0].shape, {1, 0, 0}).endAngle, 0.45 * 180.0 / 3.14159265, 1.0e-3);
    EXPECT_NEAR(VolumeOf(members[0].shape) + VolumeOf(members[1].shape), 700.0 * SectionArea(spec.family, spec.size),
                1.0);
}

TEST(FrameTest, BentMemberFollowsAnArc) {
    FrameLine arc{{500, 0, 0}, {600, 100, 0}};
    arc.arc = true;
    arc.center = {500, 100, 0};
    arc.axis = {0, 0, 1};
    const auto spec = Spec(ProfileFamily::RoundTube, "CHS 33.7x2.6");
    const auto members = Make({{{0, 0, 0}, {500, 0, 0}}, arc, {{600, 100, 0}, {600, 400, 0}}}, spec);
    ASSERT_EQ(members.size(), 3U);
    EXPECT_NEAR(members[1].length, 157.0796, 1.0e-3);
    EXPECT_NEAR(VolumeOf(members[1].shape), 157.0796 * SectionArea(spec.family, spec.size), 1.0);
}

TEST(FrameTest, ImpossibleFramesSayWhy) {
    const auto spec = Spec(ProfileFamily::SquareTube, "SHS 100x100x5");
    EXPECT_FALSE(MakeFrame({}, spec));
    EXPECT_FALSE(MakeFrame({{{0, 0, 0}, {0, 0, 0}}}, spec));
    EXPECT_FALSE(MakeFrame({{{0, 0, 0}, {500, 0, 0}}, {{0, 0, 0}, {300, 0, 0}}}, spec));
    auto butt = spec;
    butt.corner = FrameCorner::FirstRuns;
    EXPECT_FALSE(MakeFrame({{{0, 0, 0}, {500, 0, 0}}, {{500, 0, 0}, {500, 30, 0}}}, butt));
}

class FrameFeatureTest : public SketchModelTest {
protected:
    /// A Frame of SHS 40x40x3 along the lines of the sketches.
    static FeatureNode FrameOn(const std::vector<std::string>& sketches, FrameCorner corner = FrameCorner::Miter) {
        FeatureNode f;
        f.type = FeatureType::Frame;
        f.name = "Frame";
        f.referenceFeatureIds = sketches;
        f.parameters = {{param::kKind, static_cast<double>(ProfileFamily::SquareTube)},
                        {param::kSize, 5.0},
                        {param::kCorner, static_cast<double>(corner)}};
        return f;
    }
    std::string FaceTowards(const std::string& body, Vec3 n) {
        double best = 0.0;
        std::string id;
        for (const auto& f : session.ListFaces(body)) {
            const double facing = f.info.normal.x * n.x + f.info.normal.y * n.y + f.info.normal.z * n.z;
            if (f.info.surfaceType == kernel::FaceSurfaceType::Plane && facing > 0.999 && f.info.area > best) {
                best = f.info.area;
                id = f.id;
            }
        }
        EXPECT_FALSE(id.empty());
        return id;
    }
    double LengthOf(const std::string& body, Vec3 along) {
        return MeasureMember(session.GetBodyShape(body).value, along).length;
    }
};

TEST_F(FrameFeatureTest, RectangleGivesFourMembersAndTwoRowsInTheCutList) {
    const auto sketch = Sketch(Drawing().Rect({0, 0}, {600, 400}));
    const auto id = Add(FrameOn({sketch}));
    ASSERT_EQ(session.ListBodies().size(), 4U);
    for (const auto& body : session.ListBodies()) {
        EXPECT_EQ(body.name, "SHS 40x40x3");
    }
    const auto rows = CutListOf(session);
    ASSERT_EQ(rows.size(), 2U);
    EXPECT_DOUBLE_EQ(rows[0].length, 640.0);
    EXPECT_DOUBLE_EQ(rows[0].endAngle, 45.0);
    EXPECT_EQ(rows[0].bodyIds.size(), 2U);
    EXPECT_DOUBLE_EQ(rows[1].length, 440.0);
    const auto csv = CutListCsv(rows, 7850.0);
    EXPECT_NE(csv.find("1,2,\"SHS 40x40x3\",640.0,45.0,45.0,"), std::string::npos) << csv;

    // The model follows a change of the section.
    auto f = *session.GetFeature(id);
    f.parameters[param::kCorner] = static_cast<double>(FrameCorner::FirstRuns);
    ASSERT_TRUE(session.UpdateFeature(f).ok);
    EXPECT_EQ(session.ListBodies().size(), 4U);
    EXPECT_DOUBLE_EQ(CutListOf(session)[0].endAngle, 0.0);
}

TEST_F(FrameFeatureTest, MembersAreCutFromStockBars) {
    Add(FrameOn({Sketch(Drawing().Rect({0, 0}, {600, 400}))}));
    auto rows = CutListOf(session);
    auto& wire = rows.emplace_back(); // Comes from a roll
    wire.name = "Wire 0.5 mm²";
    wire.length = 900.0;
    const auto pieces = BarPiecesOf(rows);
    ASSERT_EQ(pieces.size(), 2U);
    EXPECT_EQ(pieces[0].section, "SHS 40x40x3");
    EXPECT_EQ(pieces[0].quantity, 2);
    EXPECT_EQ(pieces[1].item, 1);
    const auto plan = spark3d::generators::NestBars(pieces, {1500.0, {}, 3.0, 0.0});
    ASSERT_EQ(plan.bars.size(), 2U) << "640 + 640 and 440 + 440 leave a longer rest than 640 + 440 twice";
    EXPECT_EQ(plan.CountOf("SHS 40x40x3"), 2);
    const auto csv = BarPlanCsv(plan, rows);
    EXPECT_NE(csv.find("1,1,\"SHS 40x40x3\",1500.0,1,"), std::string::npos) << csv;
    EXPECT_NE(csv.find(",640.0,45.0,45.0,"), std::string::npos) << csv;

    rows[0].material = "Aluminum 6061-T6";
    EXPECT_EQ(BarPiecesOf(rows)[0].section, "SHS 40x40x3, Aluminum 6061-T6") << "Another material is another bar";
}

// Mirror keeps its copies in one body. The list called four legs one bent tube.
TEST_F(FrameFeatureTest, MirroredMembersAreCountedOneByOne) {
    const auto sketch = Sketch(Drawing().Chain({{100, 50}, {400, 50}}, false));
    const auto leg = session.GetFeature(Add(FrameOn({sketch})))->outputBodyId;
    FeatureNode cap;
    cap.type = FeatureType::EndCap;
    cap.targetBodyId = leg;
    cap.targetFaceIds = {FaceTowards(leg, {1, 0, 0})};
    cap.parameters = {{param::kThickness, 10.0}, {param::kKind, 1.0}, {param::kWidth, 80.0}, {param::kHeight, 80.0}};
    const auto plate = session.GetFeature(Add(cap))->outputBodyId;
    for (const auto& body : {leg, plate}) {
        for (const auto plane : {StandardPlane::YZ, StandardPlane::XZ}) {
            FeatureNode mirror;
            mirror.type = FeatureType::Mirror;
            mirror.targetBodyId = body;
            mirror.parameters = {{param::kPlane, static_cast<double>(plane)}};
            Add(mirror);
        }
    }
    const auto rows = CutListOf(session);
    ASSERT_EQ(rows.size(), 2U);
    EXPECT_EQ(rows[0].quantity, 4);
    EXPECT_FALSE(rows[0].bent);
    EXPECT_DOUBLE_EQ(rows[0].length, 300.0);
    EXPECT_DOUBLE_EQ(rows[0].endAngle, 0.0);
    EXPECT_NEAR(rows[0].volume * 4.0, Volume(leg), 1.0e-3);
    EXPECT_EQ(rows[0].bodyIds, std::vector<std::string>{leg});
    EXPECT_EQ(rows[1].quantity, 4);
    EXPECT_NEAR(rows[1].volume, 64000.0, 1.0e-3);
}

TEST(FrameTest, SizesAreListedFromSmallToLarge) {
    for (int i = 0; i < kProfileFamilies; ++i) {
        const auto family = static_cast<ProfileFamily>(i);
        auto places = SizesInOrder(family);
        std::sort(places.begin(), places.end());
        ASSERT_EQ(places.size(), ProfileSizes(family).size());
        for (std::size_t k = 0; k < places.size(); ++k) {
            EXPECT_EQ(places[k], k) << "Every size is there once";
        }
    }
    const auto rank = [](ProfileFamily family, const std::string& name) {
        const auto places = SizesInOrder(family);
        return std::find_if(places.begin(), places.end(), [&](std::size_t place) { return ProfileSizes(family)[place].name == name; }) - places.begin();
    };
    EXPECT_EQ(rank(ProfileFamily::SquareTube, "SHS 15x15x1.5"), 0);
    EXPECT_EQ(rank(ProfileFamily::SquareTube, "SHS 70x70x3") - rank(ProfileFamily::SquareTube, "SHS 60x60x5"), 1);
    EXPECT_LT(rank(ProfileFamily::AngleUs, "L 2 x 2 x 1/4"), rank(ProfileFamily::AngleUs, "L 2-1/2 x 2-1/2 x 1/4"));
    EXPECT_LT(rank(ProfileFamily::AngleUs, "L 2-1/2 x 2-1/2 x 1/4"), rank(ProfileFamily::AngleUs, "L 3 x 3 x 1/4"));
}

TEST_F(FrameFeatureTest, FittingMirroredMembersKeepsThemAll) {
    const auto sketch = Sketch(Drawing().Chain({{100, 0}, {500, 0}}, false));
    const auto member = session.GetFeature(Add(FrameOn({sketch})))->outputBodyId;
    FeatureNode mirror;
    mirror.type = FeatureType::Mirror;
    mirror.targetBodyId = member;
    mirror.parameters = {{param::kPlane, static_cast<double>(StandardPlane::YZ)}};
    Add(mirror);
    FeatureNode post;
    post.type = FeatureType::Cylinder;
    post.origin = {400, 0, -100};
    post.parameters = {{"radius", 40}, {"height", 200}};
    FeatureNode trim;
    trim.type = FeatureType::TrimMember;
    trim.targetBodyId = member;
    trim.toolBodyId = session.GetFeature(Add(post))->outputBodyId;
    trim.parameters = {{param::kKind, static_cast<double>(TrimKind::AroundBody)}};
    Add(trim);
    const auto rows = CutListOf(session);
    ASSERT_EQ(rows.size(), 2U);
    EXPECT_DOUBLE_EQ(rows[0].length, 400.0);
    EXPECT_NEAR(rows[1].length, 300.0 - std::sqrt(1600.0 - 400.0), 0.1);
}

TEST_F(FrameFeatureTest, MembersFollowA3DSketch) {
    SpaceSketch lines;
    for (const Vec3& p : {Vec3{0, 0, 0}, Vec3{0, 0, -500}, Vec3{300, 0, 0}, Vec3{300, 200, -500}}) {
        lines.points.push_back({lines.nextId++, p});
    }
    lines.curves.push_back({lines.nextId++, SpaceCurveKind::Line, {1, 2}});
    lines.curves.push_back({lines.nextId++, SpaceCurveKind::Line, {3, 4}});
    FeatureNode drawn;
    drawn.type = FeatureType::Sketch3D;
    drawn.space = std::make_shared<const SpaceSketch>(lines);
    const auto sketch = Add(drawn);
    Add(FrameOn({sketch}));
    ASSERT_EQ(session.ListBodies().size(), 2U);
    EXPECT_NEAR(LengthOf(session.ListBodies()[0].id, {0, 0, 1}), 500.0, 1.0e-6);
    const auto rows = CutListOf(session);
    ASSERT_EQ(rows.size(), 2U);
    EXPECT_NEAR(rows[0].length, std::hypot(200.0, 500.0), 0.05);

    // A spline is no member.
    SpaceSketch wavy;
    for (const Vec3& p : {Vec3{0, 900, 0}, Vec3{100, 950, 50}, Vec3{200, 900, 0}}) {
        wavy.points.push_back({wavy.nextId++, p});
    }
    wavy.curves.push_back({wavy.nextId++, SpaceCurveKind::Spline, {1, 2, 3}});
    drawn.space = std::make_shared<const SpaceSketch>(wavy);
    EXPECT_NE(Fails(FrameOn({Add(drawn)})).find("Only lines and arcs"), std::string::npos);
}

TEST_F(FrameFeatureTest, SketchesAndEdgesJoinInSpace) {
    const auto box = Box(500, 400, 300);
    auto f = FrameOn({});
    f.toolBodyId = box;
    for (const auto& edge : session.ListEdges(box)) {
        f.targetEdgeIds.push_back(edge.id);
    }
    Add(f);
    EXPECT_EQ(session.ListBodies().size(), 13U);
    std::size_t members = 0;
    for (const auto& row : CutListOf(session)) {
        members += row.bodyIds.size();
    }
    EXPECT_EQ(members, 12U);
}

TEST_F(FrameFeatureTest, MembersAreTrimmedAndExtendedToAFace) {
    const auto sketch = Sketch(Drawing().Chain({{0, 0}, {500, 0}}, false));
    Add(FrameOn({sketch}));
    const auto member = session.ListBodies()[0].id;
    const auto wall = Box(20, 200, 200, {460, -100, -100});
    FeatureNode trim;
    trim.type = FeatureType::TrimMember;
    trim.targetBodyId = member;
    trim.toolBodyId = wall;
    trim.toolFaceId = FaceTowards(wall, {-1, 0, 0});
    trim.parameters = {{param::kGap, 2.0}};
    Add(trim);
    EXPECT_NEAR(LengthOf(member, {1, 0, 0}), 458.0, 1.0e-6);

    const auto far = Box(20, 200, 200, {700, -100, -100});
    trim.toolBodyId = far;
    trim.toolFaceId = FaceTowards(far, {-1, 0, 0});
    trim.parameters = {{param::kGap, 0.0}};
    Add(trim);
    EXPECT_NEAR(LengthOf(member, {1, 0, 0}), 700.0, 1.0e-6);
    EXPECT_DOUBLE_EQ(CutListOf(session)[0].length, 700.0);
    trim.toolFaceId = FaceTowards(far, {0, 0, 1});
    EXPECT_NE(Fails(trim).find("never meets"), std::string::npos);
}

TEST_F(FrameFeatureTest, MemberFitsAroundAnotherBody) {
    const auto sketch = Sketch(Drawing().Chain({{0, 0}, {500, 0}}, false));
    Add(FrameOn({sketch}));
    const auto member = session.ListBodies()[0].id;
    FeatureNode post;
    post.type = FeatureType::Cylinder;
    post.origin = {480, 0, -100};
    post.parameters = {{"radius", 30}, {"height", 200}};
    const auto pipe = session.GetFeature(Add(post))->outputBodyId;
    FeatureNode trim;
    trim.type = FeatureType::TrimMember;
    trim.targetBodyId = member;
    trim.toolBodyId = pipe;
    trim.parameters = {{param::kKind, static_cast<double>(TrimKind::AroundBody)}};
    Add(trim);
    EXPECT_LT(Shared(session.GetBodyShape(member).value, session.GetBodyShape(pipe).value), 1.0e-3);
    EXPECT_NEAR(LengthOf(member, {1, 0, 0}), 480.0 - std::sqrt(900.0 - 400.0), 0.1);
}

TEST_F(FrameFeatureTest, CapsCloseTheEndsAndCanShortenTheMember) {
    const auto sketch = Sketch(Drawing().Chain({{0, 0}, {500, 0}}, false));
    Add(FrameOn({sketch}));
    const auto member = session.ListBodies()[0].id;
    FeatureNode cap;
    cap.type = FeatureType::EndCap;
    cap.targetBodyId = member;
    cap.targetFaceIds = {FaceTowards(member, {1, 0, 0}), FaceTowards(member, {-1, 0, 0})};
    cap.parameters = {{param::kThickness, 4.0}, {param::kShorten, 1.0}};
    const auto id = Add(cap);
    ASSERT_EQ(session.ListBodies().size(), 3U);
    EXPECT_NEAR(LengthOf(member, {1, 0, 0}), 492.0, 1.0e-6);
    const auto rows = CutListOf(session);
    ASSERT_EQ(rows.size(), 2U);
    EXPECT_EQ(rows[1].name, "Plate 40x40x4");
    EXPECT_EQ(rows[1].bodyIds.size(), 2U);
    const double corner = (4.0 - 3.14159265) * 36.0; // Its corners are as round as those of the tube.
    EXPECT_NEAR(Volume(BodyOf(id)), 4.0 * (1600.0 - corner), 0.1);

    auto f = *session.GetFeature(id);
    f.parameters = {{param::kThickness, 10.0}, {param::kKind, 1.0}, {param::kWidth, 120.0}, {param::kHeight, 100.0}};
    ASSERT_TRUE(session.UpdateFeature(f).ok);
    EXPECT_NEAR(LengthOf(member, {1, 0, 0}), 500.0, 1.0e-6);
    EXPECT_NEAR(Volume(BodyOf(id)), 120000.0, 1.0e-3);
    for (const auto& body : session.ListBodies()) { // The plates lie in the middle of the ends.
        EXPECT_NEAR(body.bounds.min.y + body.bounds.max.y, 0.0, 1.0e-3) << body.name;
        EXPECT_NEAR(body.bounds.min.z + body.bounds.max.z, 0.0, 1.0e-3) << body.name;
    }
    f.parameters = {{param::kThickness, 5.0}, {param::kMargin, 10.0}};
    ASSERT_TRUE(session.UpdateFeature(f).ok);
    EXPECT_NEAR(Volume(BodyOf(id)), 5.0 * (3600.0 - (4.0 - 3.14159265) * 256.0), 0.1); // The corners grow too.
}

TEST_F(FrameFeatureTest, GussetsStandInTheCorner) {
    const auto floor = Box(200, 100, 10);
    const auto wall = Box(10, 60, 200, {0, 20, 10});
    FeatureNode g;
    g.type = FeatureType::Gusset;
    g.targetBodyId = floor;
    g.targetFaceId = FaceTowards(floor, {0, 0, 1});
    g.toolBodyId = wall;
    g.toolFaceId = FaceTowards(wall, {1, 0, 0});
    g.parameters = {{param::kLeg, 50.0}, {param::kLeg2, 80.0}, {param::kThickness, 6.0}};
    const auto id = Add(g);
    EXPECT_NEAR(Volume(BodyOf(id)), 6.0 * 0.5 * 50.0 * 80.0, 1.0e-6);
    const auto box = session.ListBodies().back().bounds;
    EXPECT_NEAR(box.min.x, 10.0, 1.0e-3);
    EXPECT_NEAR(box.max.x, 60.0, 1.0e-3);
    EXPECT_NEAR(box.max.z, 90.0, 1.0e-3);
    EXPECT_NEAR(0.5 * (box.min.y + box.max.y), 50.0, 1.0e-3); // In the middle of what both faces share

    auto f = *session.GetFeature(id);
    f.parameters[param::kCount] = 3.0;
    f.parameters[param::kNotch] = 10.0;
    f.parameters[param::kChamfer] = 8.0;
    ASSERT_TRUE(session.UpdateFeature(f).ok);
    EXPECT_EQ(session.ListBodies().size(), 5U);
    f.parameters[param::kNotch] = 60.0;
    EXPECT_FALSE(session.UpdateFeature(f).ok);
}

TEST_F(FrameFeatureTest, FramesAreSavedWithTheDocument) {
    const auto sketch = Sketch(Drawing().Chain({{0, 0}, {500, 0}, {500, 300}}, false));
    Add(FrameOn({sketch}));
    const auto text = SerializeDocument(session.ExportState());
    ASSERT_TRUE(text) << text.error;
    const auto read = ParseDocument(text.value);
    ASSERT_TRUE(read) << read.error;
    DocumentSession other;
    ASSERT_TRUE(other.LoadState(read.value).ok);
    EXPECT_EQ(other.ListBodies().size(), 2U);
    EXPECT_EQ(CutListOf(other).size(), CutListOf(session).size());
}

} // namespace
