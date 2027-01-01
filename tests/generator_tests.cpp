#include "sketch_model_fixture.hpp"
#include "spark3d/document/bill_of_materials.hpp"
#include "spark3d/document/body_materials.hpp"
#include "spark3d/document/generated_parts.hpp"
#include "spark3d/generators/hole_sizes.hpp"
#include "spark3d/generators/keyways.hpp"

#include <algorithm>
#include <map>
#include <set>

namespace {

using namespace spark3d;
using namespace spark3d::generators;
using kernel::BooleanOp;
using kernel::KernelAdapter;
using kernel::Shape;

double VolumeOf(const Shape& shape) {
    const auto volume = KernelAdapter::ComputeVolume(shape);
    EXPECT_TRUE(volume) << volume.error;
    return volume.value;
}
double Shared(const Shape& a, const Shape& b) {
    const auto common = KernelAdapter::Boolean(a, b, BooleanOp::Common);
    return common ? VolumeOf(common.value) : 0.0; // Fails when nothing is left
}
void ExpectSolids(const kernel::Result<Shape>& part, int count, const std::string& what) {
    ASSERT_TRUE(part) << what << ": " << part.error;
    const auto report = KernelAdapter::Validate(part.value);
    EXPECT_TRUE(report.isValid) << what;
    EXPECT_EQ(report.solidCount, count) << what;
}

struct GearCase {
    const char* name;
    GearSpec spec;
    double centerDistance;
};

std::vector<GearCase> GearCases() {
    std::vector<GearCase> cases;
    const auto add = [&](const char* name, double distance, auto change) {
        GearSpec s;
        change(s);
        cases.push_back({name, s, distance});
    };
    add("Spur", 60.0, [](GearSpec&) {});
    add("FewTeeth", 52.0, [](GearSpec& s) { s.teeth = 12; });
    add("Helical", 60.0 / std::cos(20.0 * spark3d::tests::kPi / 180.0), [](GearSpec& s) { s.helixAngle = 20.0; });
    add("Ring", 40.0, [](GearSpec& s) { s.kind = GearKind::Internal; s.matingTeeth = 60; });
    add("Rack", 20.0, [](GearSpec& s) { s.kind = GearKind::Rack; s.matingTeeth = 10; });
    add("Bevel", 0.0, [](GearSpec& s) { s.kind = GearKind::Bevel; s.width = 10.0; s.matingTeeth = 30; });
    add("Worm", 50.0, [](GearSpec& s) { s.kind = GearKind::Worm; s.teeth = 1; });
    return cases;
}

class Gears : public ::testing::TestWithParam<GearCase> {};

TEST_P(Gears, MeshWithoutOverlap) {
    const auto& c = GetParam();
    const auto facts = DescribeGears(c.spec);
    ASSERT_TRUE(facts) << facts.error;
    if (c.centerDistance > 0.0) {
        EXPECT_NEAR(facts.value.centerDistance, c.centerDistance, 1.0e-6);
    }
    const auto gear = MakeGear(c.spec);
    const auto mate = MakeMatingGear(c.spec);
    ExpectSolids(gear, 1, "gear");
    ExpectSolids(mate, 1, "mating gear");
    EXPECT_LT(Shared(gear.value, mate.value), 1.0e-5 * VolumeOf(gear.value));
}

INSTANTIATE_TEST_SUITE_P(Kinds, Gears, ::testing::ValuesIn(GearCases()),
                         [](const auto& test) { return std::string(test.param.name); });

TEST(GearFactsTest, FollowsTheStandardFormulas) {
    GearSpec s;
    s.backlash = 0.1;
    const auto facts = DescribeGears(s);
    ASSERT_TRUE(facts) << facts.error;
    EXPECT_NEAR(facts.value.pitchDiameter, 40.0, 1.0e-9);
    EXPECT_NEAR(facts.value.tipDiameter, 44.0, 1.0e-9);
    EXPECT_NEAR(facts.value.rootDiameter, 35.0, 1.0e-9);
    EXPECT_NEAR(facts.value.ratio, 2.0, 1.0e-9);
    EXPECT_NEAR(facts.value.contactRatio, 1.635, 0.002);
    EXPECT_FALSE(facts.value.undercut);
    s.teeth = 12;
    EXPECT_TRUE(DescribeGears(s).value.undercut);
    s.shift = 0.4;
    EXPECT_FALSE(DescribeGears(s).value.undercut);
}

TEST(GearFactsTest, SaysWhyGearsCannotRun) {
    GearSpec s;
    s.module = 0.0;
    EXPECT_FALSE(DescribeGears(s));
    s = {};
    s.kind = GearKind::Internal;
    s.matingTeeth = 22; // Too close to the 20 teeth inside it
    EXPECT_FALSE(DescribeGears(s));
    EXPECT_FALSE(MakeGear({}, {.bore = 60.0}));
}

TEST(GearFactsTest, BoreHubAndKeywayChangeTheBody) {
    const auto plain = MakeGear({});
    const auto bored = MakeGear({}, {.bore = 16.0});
    const auto keyed = MakeGear({}, {.bore = 16.0, .hubDiameter = 28.0, .hubLength = 10.0, .keyway = true});
    ExpectSolids(bored, 1, "bored");
    ExpectSolids(keyed, 1, "keyed");
    EXPECT_NEAR(VolumeOf(plain.value) - VolumeOf(bored.value), 0.25 * spark3d::tests::kPi * 256.0 * 20.0, 0.5);
    EXPECT_NEAR(KernelAdapter::ComputeBoundingBox(keyed.value).value.max.z, 30.0, 1.0e-3);
}

TEST(ShaftTest, SectionsAddUp) {
    ShaftSpec s;
    s.endChamfer = 0.0;
    s.sections = {{20, 0, 30, 0}, {30, 0, 10, 0}, {30, 20, 15, 0}};
    const auto shaft = MakeShaft(s);
    ExpectSolids(shaft, 1, "shaft");
    const double cone = spark3d::tests::kPi * 15.0 / 3.0 * (225.0 + 150.0 + 100.0);
    EXPECT_NEAR(VolumeOf(shaft.value), spark3d::tests::kPi * (100.0 * 30.0 + 225.0 * 10.0) + cone, 0.1);
}

TEST(ShaftTest, KeyFitsItsKeyway) {
    ShaftSpec s;
    s.shoulderFillet = 0.8;
    s.sections = {{20, 0, 30, 20}, {30, 0, 20, 0}, {25, 0, 40, 25}};
    const auto shaft = MakeShaft(s);
    const auto keys = MakeShaftKeys(s);
    ExpectSolids(shaft, 1, "shaft");
    ASSERT_TRUE(keys) << keys.error;
    ASSERT_EQ(keys.value.size(), 2U);
    EXPECT_LT(Shared(shaft.value, keys.value[0]), 1.0e-3);
    EXPECT_LT(Shared(shaft.value, keys.value[1]), 1.0e-3);
}

TEST(ShaftTest, RefusesWhatDoesNotFit) {
    ShaftSpec s;
    EXPECT_FALSE(MakeShaft(s)); // No sections
    s.sections = {{20, 0, 30, 0}, {24, 0, 30, 0}};
    s.shoulderFillet = 3.0; // The shoulder is 2 mm high.
    EXPECT_FALSE(MakeShaft(s));
    s.shoulderFillet = 0.0;
    s.sections[0].keyLength = 40.0;
    EXPECT_FALSE(MakeShaft(s));
    s.sections[0].keyLength = 0.0;
    s.bore = 20.0;
    EXPECT_FALSE(MakeShaft(s));
}

TEST(SpringTest, CompressionSpringHasItsLengthAndRate) {
    for (const auto ends : {SpringEnds::Open, SpringEnds::Closed, SpringEnds::ClosedAndGround}) {
        SpringSpec s;
        s.ends = ends;
        const auto spring = MakeSpring(s);
        ExpectSolids(spring, 1, "spring");
        const auto box = KernelAdapter::ComputeBoundingBox(spring.value).value;
        EXPECT_NEAR(box.max.z - box.min.z, 50.0, 0.05);
        EXPECT_NEAR(box.max.x - box.min.x, 20.0, 0.05);
        // G d^4 / (8 D^3 n)
        EXPECT_NEAR(DescribeSpring(s).value.rate, 81500.0 * 16.0 / (8.0 * 5832.0 * 8.0), 1.0e-6);
    }
}

TEST(SpringTest, APressedSpringPushesBack) {
    SpringSpec s;
    const auto free = DescribeSpring(s).value;
    const auto pressed = PressInto(s, 40.0);
    ASSERT_TRUE(pressed) << pressed.error;
    EXPECT_NEAR(pressed.value.force, 10.0 * free.rate, 1.0e-6);
    EXPECT_NEAR(kernel::KernelAdapter::ComputeBoundingBox(MakeSpring(pressed.value.spec).value).value.max.z, 40.0, 0.05);
    EXPECT_TRUE(PressInto(s, 60.0).value.isLoose);
    EXPECT_DOUBLE_EQ(PressInto(s, 60.0).value.spec.length, 50.0);
    EXPECT_FALSE(PressInto(s, 15.0));
    s.kind = SpringKind::Disc;
    const auto disc = DescribeSpring(s).value;
    const auto nearlyFlat = PressInto(s, s.thickness + 1.0e-5);
    ASSERT_TRUE(nearlyFlat) << nearlyFlat.error;
    EXPECT_NEAR(nearlyFlat.value.force, disc.fullLoad, 0.001 * disc.fullLoad);
    s.kind = SpringKind::Extension;
    EXPECT_FALSE(PressInto(s, 40.0));
}

TEST(SpringTest, OtherKindsAreSolid) {
    SpringSpec s;
    s.kind = SpringKind::Extension;
    s.coils = 6.0;
    const auto hooked = MakeSpring(s);
    ExpectSolids(hooked, 1, "extension");
    const auto box = KernelAdapter::ComputeBoundingBox(hooked.value).value;
    EXPECT_NEAR(box.max.z - box.min.z, DescribeSpring(s).value.length + 2.0 * s.wire, 0.05);
    s.kind = SpringKind::Torsion;
    s.coils = 3.25;
    s.leftHanded = true;
    ExpectSolids(MakeSpring(s), 1, "torsion");
    s.kind = SpringKind::Disc;
    ExpectSolids(MakeSpring(s), 1, "disc");
    EXPECT_GT(DescribeSpring(s).value.fullLoad, 0.0);
}

TEST(SpringTest, DiscsCarryTheLoadsOfDin2093) {
    for (const auto& [thickness, height, load] : {std::array{3.0, 4.1, 12000.0}, std::array{2.0, 3.4, 4760.0}}) {
        SpringSpec s;
        s.kind = SpringKind::Disc;
        s.outerDiameter = 50.0;
        s.innerDiameter = 25.4;
        s.thickness = thickness;
        s.discHeight = height;
        const auto pressed = PressInto(s, height - 0.75 * (height - thickness));
        ASSERT_TRUE(pressed) << pressed.error;
        EXPECT_NEAR(pressed.value.force, load, 0.01 * load);
    }
}

TEST(SpringTest, RefusesImpossibleSprings) {
    SpringSpec s;
    s.length = 15.0; // Shorter than the coils pressed together
    EXPECT_FALSE(MakeSpring(s));
    s = {};
    s.outerDiameter = 5.0;
    EXPECT_FALSE(MakeSpring(s));
}

TEST(BearingTest, EverySizeHasItsOuterDimensions) {
    for (int i = 0; i <= static_cast<int>(BearingSeries::Thrust511); ++i) {
        const auto series = static_cast<BearingSeries>(i);
        const auto& sizes = BearingSizes(series);
        for (const auto* size : {&sizes.front(), &sizes[sizes.size() / 2], &sizes.back()}) {
            const auto bearing = MakeBearing(series, size->bore);
            ASSERT_TRUE(bearing) << bearing.error;
            EXPECT_TRUE(KernelAdapter::Validate(bearing.value).isValid);
            EXPECT_GE(KernelAdapter::Validate(bearing.value).solidCount, 8);
            const auto box = KernelAdapter::ComputeBoundingBox(bearing.value).value;
            EXPECT_NEAR(box.max.x - box.min.x, size->outer, 0.01) << BearingName(series, size->bore);
            EXPECT_NEAR(box.max.z - box.min.z, size->width, 0.01);
        }
    }
    EXPECT_EQ(BearingName(BearingSeries::Ball62, 20.0), "6204");
    EXPECT_EQ(BearingName(BearingSeries::Ball60, 10.0), "6000");
    EXPECT_EQ(BearingName(BearingSeries::Thrust511, 60.0), "51112");
    EXPECT_FALSE(MakeBearing(BearingSeries::Ball62, 21.0));
}

TEST(BoltTest, EverySizeIsASolid) {
    for (const auto& size : BoltSizes()) {
        const std::string name = BoltThreadName(size);
        ExpectSolids(MakeBolt(size, BoltHead::Hex, 60.0), 1, name);
        ExpectSolids(MakeBolt(size, BoltHead::Socket, 60.0), 1, name);
        ExpectSolids(MakeNut(size), 1, name);
        ExpectSolids(MakeWasher(size), 1, name);
        EXPECT_EQ(static_cast<bool>(MakeBolt(size, BoltHead::Countersunk, 60.0)), size.sinkKey > 0.0);
    }
    const BoltSize& m8 = *FindBoltSize(8.0);
    EXPECT_DOUBLE_EQ(StandardBoltLength(m8, 31.0), 35.0);
    EXPECT_DOUBLE_EQ(StandardBoltLength(m8, 301.0), 0.0);
    EXPECT_EQ(BoltThreadName(m8), "M8");
    EXPECT_NEAR(StrengthOf(*FindBoltSize(10.0), BoltClass::C8_8).stressArea, 58.0, 0.05);
}

TEST(BoltTest, InchSizesComeFromTheLibrary) {
    const auto* half = FindBoltSize(12.7);
    ASSERT_TRUE(half);
    EXPECT_TRUE(half->inch);
    EXPECT_EQ(BoltThreadName(*half), "1/2-13 UNC");
    EXPECT_NEAR(half->hexWidth, 0.75 * 25.4, 1.0e-9);
    EXPECT_NEAR(half->clearance, 0.562 * 25.4, 1.0e-9);
    EXPECT_NEAR(StandardBoltLength(*half, 30.0), 1.25 * 25.4, 1.0e-9);
    EXPECT_NEAR(StandardBoltLength(*half, 1.0), 0.5 * 25.4, 1.0e-9);
    EXPECT_DOUBLE_EQ(StandardBoltLength(*half, 12.5 * 25.4), 0.0);
    EXPECT_EQ(BoltLengthText(*half, 1.25 * 25.4), "1-1/4 in");
    // Published: a stress area of 0.1419 in2, and 12,050 lbf of proof load in grade 5.
    const auto strength = StrengthOf(*half, BoltClass::C8_8);
    EXPECT_NEAR(strength.stressArea / 645.16, 0.1419, 2.0e-4);
    EXPECT_NEAR(strength.proofLoad / 4.448222, 12050.0, 30.0);
    // The nut of 7/16 is wider than the head.
    const auto* odd = FindBoltSize(0.4375 * 25.4);
    ASSERT_TRUE(odd);
    EXPECT_GT(odd->nutWidth, odd->hexWidth + 1.0);
}

// --- In a document ---

using namespace spark3d::document;

class GeneratedPartTest : public spark3d::tests::SketchModelTest {
protected:
    std::map<std::string, std::string> Names() const { // By body ID
        std::map<std::string, std::string> names;
        for (const auto& body : session.ListBodies()) {
            names[body.id] = body.name;
        }
        return names;
    }
    std::string TopFace(const std::string& body) const {
        std::string best;
        double height = -1.0e9;
        for (const auto& face : session.ListFaces(body)) {
            if (face.info.normal.z > 0.99 && face.info.surfaceType == kernel::FaceSurfaceType::Plane &&
                face.info.centroid.z > height) {
                height = face.info.centroid.z;
                best = face.id;
            }
        }
        return best;
    }
    FeatureNode Bolts(const std::string& lower, const std::string& upper) const {
        FeatureNode f;
        f.type = FeatureType::BoltedJoint;
        f.name = "Bolts";
        f.targetBodyId = upper;
        f.targetFaceId = TopFace(upper);
        if (!lower.empty()) {
            f.toolBodyIds = {lower};
        }
        f.parameters = {{param::kDiameter, 8.0}};
        return f;
    }
    double Volume(const std::string& body) const { return VolumeOf(session.GetBodyShape(body).value); }
};

TEST_F(GeneratedPartTest, GearPairMakesTwoBodiesAndStaysEditable) {
    FeatureNode f;
    f.type = FeatureType::GearPair;
    f.name = "Gears";
    f.origin = {10, 0, 0};
    f.parameters = {{param::kModule, 2.0}, {param::kTeeth, 20.0}, {param::kTeeth2, 30.0}, {param::kWidth, 10.0}};
    const auto id = Add(f);
    ASSERT_EQ(session.ListBodies().size(), 2U);
    auto made = *session.GetFeature(id);
    EXPECT_EQ(Names().at(made.outputBodyId), "Gear 20 teeth");
    EXPECT_EQ(Names().at(made.outputBodyId + ".mate"), "Gear 30 teeth");
    const double before = Volume(made.outputBodyId + ".mate");
    made.parameters[param::kTeeth2] = 40.0;
    ASSERT_TRUE(session.UpdateFeature(made).ok);
    EXPECT_GT(Volume(made.outputBodyId + ".mate"), before);
    made.parameters[param::kMake] = static_cast<double>(GearsMade::First);
    ASSERT_TRUE(session.UpdateFeature(made).ok);
    EXPECT_EQ(session.ListBodies().size(), 1U);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_EQ(session.ListBodies().size(), 2U);
}

TEST_F(GeneratedPartTest, TrackHasItsWheelsAndStaysEditable) {
    FeatureNode f;
    f.type = FeatureType::Track;
    f.name = "Track";
    f.parameters = {{param::kAxis, 1.0}, {param::kBore, 4.0}};
    const auto added = session.GetFeature(Add(f));
    ASSERT_TRUE(added);
    auto made = *added;
    ASSERT_EQ(session.ListBodies().size(), 3U);
    EXPECT_EQ(Names().at(made.outputBodyId), "Track wheel, 10 teeth");
    EXPECT_EQ(Names().at(made.outputBodyId + ".track"), "Track 12 x 25, 30 links");
    const double bar = Volume(made.outputBodyId + ".track");
    EXPECT_LT(Volume(made.outputBodyId), Volume(made.outputBodyId + ".mate") - 100.0) << "its bore";
    made.parameters[param::kKind] = static_cast<double>(TrackPad::Flat);
    ASSERT_TRUE(session.UpdateFeature(made).ok);
    EXPECT_GT(Volume(made.outputBodyId + ".track"), bar);
    made.parameters[param::kMake] = static_cast<double>(TrackParts::WithoutTrack);
    ASSERT_TRUE(session.UpdateFeature(made).ok);
    EXPECT_EQ(session.ListBodies().size(), 2U);
    made.parameters[param::kMake] = static_cast<double>(TrackParts::OnlyTrack);
    ASSERT_TRUE(session.UpdateFeature(made).ok);
    EXPECT_EQ(session.ListBodies().size(), 1U);
    made.parameters[param::kMake] = static_cast<double>(TrackParts::OnlyLink);
    made.parameters[param::kDistance] = 1.0; // Does not count for one link
    ASSERT_TRUE(session.UpdateFeature(made).ok);
    EXPECT_EQ(Names().at(made.outputBodyId), "Track link 12 x 25");
    EXPECT_EQ(Names().at(made.outputBodyId + ".pin"), "Track pin 1.75 x 25");
    made.parameters[param::kMake] = 0.0;
    EXPECT_NE(session.UpdateFeature(made).error.find("too close"), std::string::npos);
}

TEST_F(GeneratedPartTest, ASpringFollowsTheGapBetweenTwoParts) {
    const auto lower = Box(40, 40, 10);
    const auto upper = Box(40, 40, 10, {0, 0, 50});
    std::string under;
    for (const auto& face : session.ListFaces(upper)) {
        if (face.info.normal.z < -0.99) {
            under = face.id;
        }
    }
    FeatureNode f;
    f.type = FeatureType::Spring;
    f.name = "Spring";
    f.targetBodyId = lower;
    f.targetFaceId = TopFace(lower);
    f.toolBodyId = upper;
    f.toolFaceId = under;
    const auto id = Add(f);
    const auto height = [&]() {
        const auto body = session.GetFeature(id)->outputBodyId;
        const auto box = kernel::KernelAdapter::ComputeBoundingBox(session.GetBodyShape(body).value).value;
        return box.max.z - box.min.z;
    };
    EXPECT_NEAR(height(), 40.0, 0.05);
    std::string upperId;
    for (const auto& each : session.ListFeatures()) {
        upperId = each.outputBodyId == upper ? each.id : upperId;
    }
    auto moved = *session.GetFeature(upperId);
    moved.origin.z = 45.0;
    const auto result = session.UpdateFeature(moved);
    ASSERT_TRUE(result.ok) << result.error;
    EXPECT_NEAR(height(), 35.0, 0.05);
    moved.origin.z = 20.0; // Less than the coils need
    EXPECT_FALSE(session.UpdateFeature(moved).ok);
    EXPECT_NEAR(height(), 35.0, 0.05);
}

TEST_F(GeneratedPartTest, BearingSitsOnAShaft) {
    FeatureNode shaft;
    shaft.type = FeatureType::Shaft;
    shaft.name = "Shaft";
    shaft.parameters = {{param::kCount, 2.0}, {param::kKeys, 1.0}, {"diameter1", 25.0}, {"length1", 50.0},
                        {"key1", 30.0}, {"diameter2", 20.0}, {"length2", 20.0}};
    const auto id = Add(shaft);
    const auto body = session.GetFeature(id)->outputBodyId;
    ASSERT_TRUE(Names().contains(body + ".key1"));
    std::string round;
    for (const auto& face : session.ListFaces(body)) {
        if (face.info.surfaceType == kernel::FaceSurfaceType::Cylinder && face.info.centroid.z > 51.0) {
            round = face.id;
        }
    }
    ASSERT_FALSE(round.empty());
    FeatureNode bearing;
    bearing.type = FeatureType::Bearing;
    bearing.targetBodyId = body;
    bearing.targetFaceId = round;
    bearing.parameters = {{param::kKind, 1.0}, {param::kBore, 20.0}};
    const auto placed = session.GetFeature(Add(bearing))->outputBodyId;
    EXPECT_EQ(Names().at(placed), "Bearing 6204");
    const auto box = KernelAdapter::ComputeBoundingBox(session.GetBodyShape(placed).value).value;
    EXPECT_GE(box.min.z, 49.9);
    EXPECT_NEAR(box.min.x + box.max.x, 0.0, 1.0e-3); // Around the axis of the shaft
    EXPECT_LT(Shared(session.GetBodyShape(placed).value, session.GetBodyShape(body).value), 1.0e-3);
}

TEST_F(GeneratedPartTest, BoltedJointDrillsBothPlates) {
    const auto lower = Box(60, 40, 10);
    const auto upper = Box(60, 40, 12, {0, 0, 10});
    const double before = Volume(lower);
    const auto made = session.GetFeature(Add(Bolts(lower, upper)))->outputBodyId;
    const auto names = Names();
    ASSERT_EQ(names.size(), 6U); // Two plates, bolt, nut and two washers
    // 22 mm of plates, 3.2 of washers, 6.8 of nut and two turns of thread make 34.5.
    EXPECT_EQ(names.at(made), "Hex bolt M8 x 35");
    EXPECT_EQ(names.at(made + ".nut1"), "Hex nut M8");
    EXPECT_NEAR(before - Volume(lower), 0.25 * spark3d::tests::kPi * 81.0 * 10.0, 0.1);
    for (const auto& [id, name] : names) {
        for (const auto& [other, otherName] : names) {
            if (id < other) {
                EXPECT_LT(Shared(session.GetBodyShape(id).value, session.GetBodyShape(other).value), 1.0e-3)
                    << name << " and " << otherName;
            }
        }
    }
}

TEST_F(GeneratedPartTest, ABoltHoldsTheNearFlangeOfABeamAndBothWallsOfATube) {
    // A channel and a tube lie under the same plate: 100 mm wide, walls of 10 mm.
    const auto hollow = [&](double x, double width) {
        const auto outside = Box(100, 400, 100, {x, 0, 0});
        FeatureNode cut;
        cut.type = FeatureType::CombineBodies;
        cut.targetBodyId = outside;
        cut.toolBodyIds = {Box(width, 420, 80, {x + 10, -10, 10})};
        cut.booleanOp = BooleanOp::Cut;
        Add(cut);
        return outside;
    };
    struct Case {
        double width;
        const char* bolt;
        double walls;
    };
    for (const auto& c : {Case{100.0, "Hex bolt M8 x 35", 10.0}, Case{80.0, "Hex bolt M8 x 130", 20.0}}) {
        const auto profile = hollow(0, c.width);
        const auto plate = Box(100, 400, 12, {0, 0, 100});
        const double before = Volume(profile);
        const auto made = session.GetFeature(Add(Bolts(profile, plate)))->outputBodyId;
        EXPECT_EQ(Names().at(made), c.bolt);
        EXPECT_NEAR(before - Volume(profile), 0.25 * spark3d::tests::kPi * 81.0 * c.walls, 0.1) << c.bolt;
        EXPECT_LT(Shared(session.GetBodyShape(profile).value, session.GetBodyShape(made + ".nut1").value), 1.0e-3);
        while (!session.ListFeatures().empty()) {
            ASSERT_TRUE(session.RemoveFeature(session.ListFeatures().back().id).ok);
        }
    }
}

TEST_F(GeneratedPartTest, BoltsWashersAndNutsAreOfSteel) {
    const auto lower = Box(60, 40, 10);
    const auto upper = Box(60, 40, 12, {0, 0, 10});
    const auto bolt = session.GetFeature(Add(Bolts(lower, upper)))->outputBodyId;
    const auto materials = document::BodyMaterials(session);
    EXPECT_EQ(document::FastenerBodies(session).size(), session.ListBodies().size() - 2);
    EXPECT_EQ(materials.size(), session.ListBodies().size() - 2) << "the plates have the material of the document";
    EXPECT_EQ(materials.at(bolt), document::kStandardPartMaterial);
    EXPECT_EQ(materials.at(bolt + ".nut1"), document::kStandardPartMaterial);

    const auto density = [](const std::string& material, const document::ComponentPart*) { return material == "Brass" ? 8500.0 : 1000.0; };
    int fasteners = 0;
    for (const auto& line : document::BillOfMaterials(session, "Wood", "Generic", density)) {
        const bool isPlate = line.bodies.front() == lower || line.bodies.front() == upper;
        EXPECT_EQ(line.isFastener, !isPlate) << line.name;
        EXPECT_EQ(line.material, isPlate ? "Wood" : document::kStandardPartMaterial) << line.name;
        fasteners += line.isFastener ? line.count : 0;
    }
    EXPECT_EQ(fasteners, static_cast<int>(materials.size()));

    ASSERT_TRUE(document::SetBodyMaterials(session, {bolt}, "Brass").ok);
    EXPECT_EQ(document::BodyMaterials(session).at(bolt), "Brass") << "a chosen material comes first";
    EXPECT_EQ(session.Record("bodyMaterials").find("nut"), std::string::npos) << "only what was chosen is saved";
    ASSERT_TRUE(document::SetBodyMaterials(session, {bolt}, "").ok);
    EXPECT_EQ(document::BodyMaterials(session).at(bolt), document::kStandardPartMaterial);
}

TEST_F(GeneratedPartTest, EdgesPlaceABolt) {
    const auto lower = Box(60, 40, 10);
    const auto upper = Box(60, 40, 12, {0, 0, 10});
    auto f = Bolts(lower, upper);
    const auto edgeAt = [&](double x, double y) {
        for (const auto& edge : session.ListEdges(upper)) {
            const auto& at = edge.info.midpoint;
            if (std::abs(at.x - x) + std::abs(at.y - y) + std::abs(at.z - 22.0) < 1.0e-6) {
                return edge.id;
            }
        }
        return std::string();
    };
    f.targetEdgeIds = {edgeAt(0, 20), edgeAt(30, 0)};
    f.parameters[param::kEdgeDistance1] = 15.0;
    f.parameters[param::kEdgeDistance2] = 12.0;
    const auto id = Add(f);
    const auto middle = [&]() {
        const auto box = KernelAdapter::ComputeBoundingBox(session.GetBodyShape(session.GetFeature(id)->outputBodyId).value).value;
        return std::pair(0.5 * (box.min.x + box.max.x), 0.5 * (box.min.y + box.max.y));
    };
    EXPECT_NEAR(middle().first, 15.0, 1.0e-3);
    EXPECT_NEAR(middle().second, 12.0, 1.0e-3);
    auto made = *session.GetFeature(id);
    made.parameters[param::kEdgeDistance1] = 25.0;
    ASSERT_TRUE(session.UpdateFeature(made).ok);
    EXPECT_NEAR(middle().first, 25.0, 1.0e-3);
}

TEST_F(GeneratedPartTest, ScrewsGoIntoThreadedHolesAtSketchPoints) {
    const auto lower = Box(80, 40, 30);
    const auto upper = Box(80, 40, 8, {0, 0, 30});
    auto f = Bolts(lower, upper);
    f.referenceFeatureId = Sketch(spark3d::tests::Drawing()
                                      .Mark(On(StandardPlane::XY, {15, 20, 0}))
                                      .Mark(On(StandardPlane::XY, {65, 20, 0})));
    f.parameters[param::kKind] = static_cast<double>(BoltHead::Countersunk);
    f.parameters[param::kEnd] = static_cast<double>(BoltEnd::ThreadedHole);
    const double before = Volume(lower);
    const auto made = session.GetFeature(Add(f))->outputBodyId;
    const auto names = Names();
    ASSERT_EQ(names.size(), 4U); // No nuts and no washers
    EXPECT_EQ(names.at(made), "Countersunk screw M8 x 20");
    EXPECT_TRUE(names.contains(made + ".bolt2"));
    // Two blind holes of 6.75 mm: 12 mm of screw, three turns of thread and the tip of the drill
    const double r = 3.375;
    const double tip = r / std::tan(59.0 * spark3d::tests::kPi / 180.0);
    EXPECT_NEAR(before - Volume(lower), 2.0 * spark3d::tests::kPi * r * r * (15.75 + tip / 3.0), 0.5);
}

TEST_F(GeneratedPartTest, CountersunkScrewsFitTheirHoles) {
    struct Case {
        double diameter;
        const char* screw;
        const char* nut;
        const char* washer;
    };
    for (const auto& c : {Case{8.0, "Countersunk screw M8 x 35", "Hex nut M8", "Washer M8"},
                          Case{9.525, "Countersunk screw 3/8-16 UNC x 1-1/2 in", "Hex nut 3/8-16 UNC", "Washer 3/8"}}) {
        const auto lower = Box(60, 40, 10, {0, 0, 0});
        const auto upper = Box(60, 40, 12, {0, 0, 10});
        auto f = Bolts(lower, upper);
        f.parameters[param::kDiameter] = c.diameter;
        f.parameters[param::kKind] = static_cast<double>(BoltHead::Countersunk);
        const auto feature = Add(f);
        const auto made = session.GetFeature(feature)->outputBodyId;
        const auto names = Names();
        EXPECT_EQ(names.at(made), c.screw);
        EXPECT_EQ(names.at(made + ".nut1"), c.nut);
        EXPECT_EQ(names.at(made + ".nutwasher1"), c.washer);
        for (const auto& plate : {lower, upper}) {
            for (const char* part : {"", ".nut1", ".nutwasher1"}) {
                EXPECT_LT(Shared(session.GetBodyShape(plate).value, session.GetBodyShape(made + part).value), 1.0e-3)
                    << c.screw << part;
            }
        }
        while (!session.ListFeatures().empty()) {
            ASSERT_TRUE(session.RemoveFeature(session.ListFeatures().back().id).ok);
        }
    }
}
TEST_F(GeneratedPartTest, BoltedJointFollowsAThickerPlateAndRefusesNonsense) {
    const auto lower = Box(60, 40, 10);
    const auto upper = Box(60, 40, 12, {0, 0, 10});
    const auto away = Box(10, 10, 10, {200, 0, 0});
    auto f = Bolts(away, upper);
    EXPECT_NE(Fails(f).find("No bolt goes through"), std::string::npos);
    f = Bolts(lower, upper);
    f.parameters[param::kLength] = 20.0;
    EXPECT_NE(Fails(f).find("too short"), std::string::npos);
    f.parameters[param::kLength] = 0.0;
    f.parameters[param::kDiameter] = 9.0;
    EXPECT_FALSE(Fails(f).empty());
    f.parameters[param::kDiameter] = 8.0;
    const auto made = session.GetFeature(Add(f))->outputBodyId;
    auto plate = session.ListFeatures().at(1);
    plate.parameters["dz"] = 25.0;
    const auto changed = session.UpdateFeature(plate);
    ASSERT_TRUE(changed.ok) << changed.error;
    EXPECT_EQ(Names().at(made), "Hex bolt M8 x 50");
}

TEST_F(GeneratedPartTest, SavedPartsComeBack) {
    FeatureNode spring;
    spring.type = FeatureType::Spring;
    spring.name = "Spring";
    spring.parameters = {{param::kKind, 0.0}, {param::kEnds, 0.0}, {param::kTurns, 4.0}, {param::kLength, 30.0}};
    Add(spring);
    const auto lower = Box(60, 40, 10, {50, 0, 0});
    const auto upper = Box(60, 40, 12, {50, 0, 10});
    Add(Bolts(lower, upper));
    const auto text = SerializeDocument(session.ExportState());
    ASSERT_TRUE(text) << text.error;
    const auto read = ParseDocument(text.value);
    ASSERT_TRUE(read) << read.error;
    DocumentSession other;
    ASSERT_TRUE(other.LoadState(read.value).ok);
    ASSERT_EQ(other.ListBodies().size(), session.ListBodies().size());
    for (const auto& body : session.ListBodies()) {
        EXPECT_NEAR(VolumeOf(other.GetBodyShape(body.id).value), body.volume, 1.0e-3) << body.name;
    }
}

TEST(HoleSizes, FollowTheStandards) {
    using namespace spark3d::generators;
    EXPECT_DOUBLE_EQ(ClearanceHole(8, HoleFit::Close), 8.4);
    EXPECT_DOUBLE_EQ(ClearanceHole(7.3, HoleFit::Normal), 0.0);
    for (const auto& size : BoltSizes()) { // The two tables agree.
        EXPECT_NEAR(ClearanceHole(size.diameter, HoleFit::Normal), size.clearance, 0.02) << size.diameter;
        EXPECT_GT(SeatFor(size.diameter, HoleFastener::Socket).diameter, size.socketDiameter) << size.diameter;
        EXPECT_GT(SeatFor(size.diameter, HoleFastener::Hex).diameter, size.washerOuter) << size.diameter;
    }
    EXPECT_DOUBLE_EQ(SeatFor(8, HoleFastener::Socket).diameter, 15.0);
    EXPECT_DOUBLE_EQ(SeatFor(8, HoleFastener::Countersunk).angleDeg, 90.0);

    const auto& npt = TaperThreads(TaperStandard::Npt);
    EXPECT_EQ(npt[4].name, "1/2-14 NPT");
    EXPECT_NEAR(npt[4].diameter / 25.4 + 0.8 / 14, 0.77843, 1.0e-4); // Pitch diameter of ASME B1.20.1
    EXPECT_NEAR(npt[9].diameter / 25.4 + 0.8 / 11.5, 2.29627, 1.0e-4);
    TaperStandard standard{};
    const auto& half = TaperThreads(TaperStandard::Iso7)[4];
    ASSERT_NE(FindTaperThread(half.diameter, half.pitch, &standard), nullptr);
    EXPECT_EQ(standard, TaperStandard::Iso7);
    EXPECT_NEAR(half.diameter, 18.631, 1.0e-3);
}

} // namespace
