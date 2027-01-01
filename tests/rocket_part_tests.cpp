#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/rocket_parts.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/rocketry/aerodynamics.hpp"
#include "spark3d/rocketry/flight_setup.hpp"
#include "spark3d/rocketry/parts_catalog.hpp"
#include "spark3d/rocketry/mass_properties.hpp"
#include "spark3d/rocketry/materials.hpp"
#include "spark3d/rocketry/recovery.hpp"
#include "spark3d/rocketry/rocket_shapes.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <map>
#include <numbers>
#include <string>

namespace {

using namespace spark3d;
using document::DocumentSession;
using document::FeatureNode;
using document::FeatureType;
using kernel::KernelAdapter;
using rocketry::NoseShape;
namespace param = document::param;

constexpr double kPi = std::numbers::pi;

class RocketPartTest : public ::testing::Test {
protected:
    document::CommandResult Try(FeatureType type, const std::string& joins,
                                std::map<std::string, double> values, const char* name = "Part") {
        FeatureNode f;
        f.type = type;
        f.name = name;
        f.toolBodyId = joins;
        f.parameters = std::move(values);
        for (const auto& [key, value] : f.parameters) {
            EXPECT_TRUE(document::IsKnownParameter(type, key)) << key;
        }
        return session.AddFeature(f);
    }
    std::string Add(FeatureType type, const std::string& joins, std::map<std::string, double> values = {},
                    const char* name = "Part") {
        const auto result = Try(type, joins, std::move(values), name);
        EXPECT_TRUE(result.ok) << result.error;
        EXPECT_TRUE(session.ValidateAll());
        return result.affectedBodyIds.empty() ? std::string() : result.affectedBodyIds.front();
    }
    /// A small rocket for 18 mm motors.
    void AddRocket() {
        nose = Add(FeatureType::RocketNose, {}, {{param::kDiameter, 25.0}, {param::kLength, 80.0}}, "Nose");
        tube = Add(FeatureType::RocketTube, nose, {{param::kLength, 250.0}}, "Tube");
        Add(FeatureType::RocketFins, tube, {}, "Fins");
        Add(FeatureType::RocketMotorMount, tube, {}, "Mount");
        Add(FeatureType::RocketLug, tube, {}, "Lug");
        Add(FeatureType::RocketLoad, tube, {{param::kMass, 6.0}, {param::kCanopy, 300.0}}, "Parachute");
    }
    kernel::BoundingBox Bounds(const std::string& body) const {
        for (const auto& b : session.ListBodies()) {
            if (b.id == body) {
                return b.bounds;
            }
        }
        ADD_FAILURE() << "there is no " << body;
        return {};
    }
    std::string FeatureNamed(const std::string& name) const {
        for (const auto& f : session.ListFeatures()) {
            if (f.name == name) {
                return f.id;
            }
        }
        return {};
    }

    DocumentSession session;
    std::string nose;
    std::string tube;
};

/// Volume by slices, which does not trust the solid modeler with curved outlines.
double SlicedVolume(const kernel::Shape& shape, double bottom, double top) {
    constexpr int kSlices = 16;
    const double height = (top - bottom) / kSlices;
    double volume = 0.0;
    for (int i = 0; i < kSlices; ++i) {
        const double z = bottom + (i + 0.5) * height;
        const auto slab = KernelAdapter::MakeCylinder(500.0, 0.01, {{0, 0, z - 0.005}, {0, 0, 1}});
        const auto piece = KernelAdapter::Boolean(shape, slab.value, kernel::BooleanOp::Common);
        volume += KernelAdapter::ComputeVolume(piece.value).value / 0.01 * height;
    }
    return volume;
}

TEST(RocketShapes, EveryNoseHasTheVolumeThatItsWeightIsCalculatedFrom) {
    for (const auto shape : {NoseShape::Conical, NoseShape::Ogive, NoseShape::Ellipsoid, NoseShape::PowerSeries,
                             NoseShape::ParabolicSeries, NoseShape::HaackSeries}) {
        for (const double wall : {0.0015, 0.0125}) {
            rocketry::BodySection s;
            s.length = 0.08;
            s.aftRadius = 0.0125;
            s.wallThickness = wall;
            s.density = 1.0;
            s.shape = shape;
            s.shapeParameter = document::UsualShapeParameter(shape);
            const auto solid = rocketry::MakeRocketSection(s);
            ASSERT_TRUE(solid) << solid.error;
            ASSERT_TRUE(KernelAdapter::Validate(solid.value).isValid);
            rocketry::RocketDesign design;
            design.body = {s};
            const double expected = 1.0e9 * rocketry::EmptyMass(design).mass;
            EXPECT_NEAR(SlicedVolume(solid.value, -80.0, 0.0), expected, 0.015 * expected)
                << static_cast<int>(shape) << " wall " << wall;
        }
    }
}

TEST(RocketShapes, TransitionKeepsShouldersOnBothSides) {
    rocketry::BodySection s;
    s.length = 0.04;
    s.foreRadius = 0.0125;
    s.aftRadius = 0.02;
    s.wallThickness = 0.001;
    const auto solid = rocketry::MakeRocketSection(s, {0.015, 0.0119}, {0.01, 0.0194});
    ASSERT_TRUE(solid) << solid.error;
    const auto box = KernelAdapter::ComputeBoundingBox(solid.value).value;
    EXPECT_NEAR(box.max.z, 15.0, 1e-3);
    EXPECT_NEAR(box.min.z, -50.0, 1e-3);
    EXPECT_NEAR(box.max.x, 20.0, 1e-3);
    // Open from end to end
    const auto rod = KernelAdapter::MakeCylinder(10.8, 100.0, {{0, 0, -70}, {0, 0, 1}});
    const auto common = KernelAdapter::Boolean(solid.value, rod.value, kernel::BooleanOp::Common);
    EXPECT_LT(common ? KernelAdapter::ComputeVolume(common.value).value : 0.0, 1e-6);
}

TEST(RocketShapes, ShortAndSolidPiecesAreMade) {
    rocketry::BodySection s;
    s.length = 0.003;
    s.foreRadius = 0.02;
    s.aftRadius = 0.01;
    for (const double wall : {0.001, 0.02}) {
        s.wallThickness = wall;
        const auto solid = rocketry::MakeRocketSection(s);
        ASSERT_TRUE(solid) << solid.error;
        EXPECT_TRUE(KernelAdapter::Validate(solid.value).isValid);
    }
    s.aftRadius = 0.0; // Closed at the back
    s.length = 0.03;
    s.wallThickness = 0.002;
    const auto closed = rocketry::MakeRocketSection(s);
    ASSERT_TRUE(closed) << closed.error;
    EXPECT_NEAR(KernelAdapter::ComputeBoundingBox(closed.value).value.min.z, -30.0, 1e-3);
}

TEST_F(RocketPartTest, PartsStandBehindEachOther) {
    AddRocket();
    EXPECT_EQ(session.ListBodies().size(), 9U); // Nose, tube, 3 fins, mount, 2 rings, lug
    EXPECT_NEAR(Bounds(nose).max.z, 0.0, 1e-3);
    EXPECT_NEAR(Bounds(nose).min.z, -95.0, 1e-3); // With its shoulder
    EXPECT_NEAR(Bounds(tube).max.z, -80.0, 1e-3);
    EXPECT_NEAR(Bounds(tube).min.z, -330.0, 1e-3);
    EXPECT_NEAR(Bounds(tube).max.x, 12.5, 1e-3);

    const auto rockets = document::RocketsOf(session.ListFeatures());
    ASSERT_EQ(rockets.size(), 1U);
    const auto& r = rockets.front();
    EXPECT_TRUE(r.design.Problems().empty());
    EXPECT_EQ(r.featureIds.size(), 6U);
    EXPECT_NEAR(r.design.BodyLength(), 0.33, 1e-9);
    EXPECT_NEAR(r.design.MountOf(0).diameter, 0.0182, 1e-9);
    EXPECT_NEAR(r.design.MountOf(0).aftPosition, 0.335, 1e-9);
    ASSERT_EQ(r.parachutes.size(), 1U);
    EXPECT_NEAR(r.parachutes.front().diameter, 0.3, 1e-9);
    EXPECT_EQ(r.parachutes.front().opening, rocketry::ParachuteOpening::Charge);
    EXPECT_GT(rocketry::StabilityMargin(rocketry::RocketAerodynamics(r.design),
                                        rocketry::EmptyMass(r.design).centerOfGravity), 1.0);
}

TEST_F(RocketPartTest, FinsStandAroundTheTubeAndDoNotCutIntoIt) {
    AddRocket();
    const auto fins = session.GetFeature(FeatureNamed("Fins"));
    ASSERT_TRUE(fins);
    const auto first = Bounds(fins->outputBodyId);
    EXPECT_NEAR(first.max.x, std::sqrt(12.5 * 12.5 - 1.0) + 35.0, 1e-3);
    EXPECT_NEAR(first.max.y, 1.0, 1e-3);
    EXPECT_NEAR(first.max.z, -280.0, 1e-3);
    EXPECT_NEAR(first.min.z, -335.0, 1e-3); // The tip is swept 5 mm past the tube.
    const auto second = Bounds(fins->outputBodyId + ".fin2");
    EXPECT_GT(second.max.y, 35.0);
    EXPECT_LT(second.min.x, -20.0);
    const double area = 0.5 * (50.0 + 30.0) * 35.0;
    EXPECT_NEAR(session.GetBodyVolume(fins->outputBodyId).value, 2.0 * area, 1e-3);
    const auto common = KernelAdapter::Boolean(session.GetBodyShape(fins->outputBodyId).value,
                                               session.GetBodyShape(tube).value, kernel::BooleanOp::Common);
    EXPECT_LT(common ? KernelAdapter::ComputeVolume(common.value).value : 0.0, 4.0); // 0.04 mm at the root
}

TEST_F(RocketPartTest, FreeFinsKeepTheirCorners) {
    AddRocket();
    auto f = *session.GetFeature(FeatureNamed("Fins"));
    f.parameters[param::kKind] = static_cast<double>(document::FinOutline::Free);
    // More corners than a plain fin has, with teeth in the back edge. The first one is not at 0.
    f.polygon = {{5.0, 0.0}, {25.0, 40.0}, {45.0, 40.0}};
    for (int tooth = 0; tooth < 6; ++tooth) {
        f.polygon.push_back({50.0, 36.0 - 6.0 * tooth});
        f.polygon.push_back({45.0, 33.0 - 6.0 * tooth});
    }
    f.polygon.push_back({55.0, 0.0});
    const auto changed = session.UpdateFeature(f);
    ASSERT_TRUE(changed.ok) << changed.error;
    double area = 0.0;
    for (std::size_t i = 0; i < f.polygon.size(); ++i) {
        const auto& a = f.polygon[i];
        const auto& b = f.polygon[(i + 1) % f.polygon.size()];
        area += 0.5 * (b.u * a.v - a.u * b.v);
    }
    const auto fins = session.GetFeature(FeatureNamed("Fins"));
    EXPECT_NEAR(session.GetBodyVolume(fins->outputBodyId).value, 2.0 * area, 1e-3);
    EXPECT_NEAR(Bounds(fins->outputBodyId).max.z, -280.0, 1e-3); // The root is 50 mm long.
    const auto design = document::RocketsOf(session.ListFeatures()).front().design;
    rocketry::RocketDesign alone;
    alone.fins = design.fins;
    EXPECT_NEAR(1000.0 * rocketry::EmptyMass(alone).mass, 3.0 * 170e-6 * 2.0 * area, 0.002);
    EXPECT_TRUE(design.Problems().empty());

    f.polygon[1].v = -1.0;
    const auto refused = session.UpdateFeature(f);
    EXPECT_FALSE(refused.ok);
    EXPECT_NE(refused.error.find("Corner 2"), std::string::npos) << refused.error;
}

TEST_F(RocketPartTest, EverythingBehindFollowsAChange) {
    AddRocket();
    auto f = *session.GetFeature(FeatureNamed("Nose"));
    f.parameters[param::kLength] = 100.0;
    f.parameters[param::kDiameter] = 30.0;
    ASSERT_TRUE(session.UpdateFeature(f).ok);
    EXPECT_NEAR(Bounds(tube).max.z, -100.0, 1e-3);
    EXPECT_NEAR(Bounds(tube).max.x, 15.0, 1e-3); // Its diameter follows the nose.
    EXPECT_NEAR(Bounds(session.GetFeature(FeatureNamed("Fins"))->outputBodyId).max.z, -300.0, 1e-3);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_NEAR(Bounds(tube).max.z, -80.0, 1e-3);
}

TEST_F(RocketPartTest, WeightOfTheDesignMatchesTheSolids) {
    AddRocket();
    const auto design = document::RocketsOf(session.ListFeatures()).front().design;
    // Densities in grams per cubic millimeter, in the order that the bodies were made
    const std::map<std::string, double> densities{{"Tube", 680e-6}, {"Fins", 170e-6}, {"Mount", 680e-6}, {"Lug", 680e-6}};
    double grams = 6.0;
    for (const auto& body : session.ListBodies()) {
        double density = 0.0;
        for (const auto& [name, value] : densities) {
            density = body.name.starts_with(name) ? value : density;
        }
        density = body.name.starts_with("Centering") ? 630e-6 : body.name == "Nose" ? 1050e-6 : density;
        ASSERT_GT(density, 0.0) << body.name;
        const double volume = body.name == "Nose" ? SlicedVolume(session.GetBodyShape(body.id).value, -95.0, 0.0)
                                                  : session.GetBodyVolume(body.id).value;
        grams += density * volume;
    }
    EXPECT_NEAR(1000.0 * rocketry::EmptyMass(design).mass, grams, 0.01 * grams);
}

TEST_F(RocketPartTest, MeasuredWeightReplacesTheCalculatedOne) {
    const auto weigh = [&](FeatureType type, const std::string& joins, std::map<std::string, double> values) {
        const auto before = document::RocketsOf(session.ListFeatures());
        const double old = before.empty() ? 0.0 : rocketry::EmptyMass(before.front().design).mass;
        values[param::kMass] = 12.0;
        const auto body = Add(type, joins, std::move(values));
        const auto after = document::RocketsOf(session.ListFeatures());
        EXPECT_NEAR(1000.0 * (rocketry::EmptyMass(after.front().design).mass - old), 12.0, 1e-6)
            << static_cast<int>(type);
        return body;
    };
    nose = weigh(FeatureType::RocketNose, {}, {});
    const auto step = weigh(FeatureType::RocketTransition, nose, {{param::kDiameterEnd, 40.0}, {param::kShoulderLength2, 10.0}});
    tube = weigh(FeatureType::RocketTube, step, {});
    weigh(FeatureType::RocketMotorMount, tube, {});
    weigh(FeatureType::RocketFins, tube, {{param::kKind, 1.0}});
    weigh(FeatureType::RocketLug, tube, {});
    weigh(FeatureType::RocketLug, tube, {{param::kKind, 1.0}});
    weigh(FeatureType::RocketLoad, tube, {{param::kKind, 2.0}});
}

TEST_F(RocketPartTest, RailButtonsStandOnTheTube) {
    AddRocket();
    const auto guide = Add(FeatureType::RocketLug, tube,
                           {{param::kKind, 1.0}, {param::kCount, 2.0}, {param::kSpacing, 150.0}, {param::kOffset, 40.0}, {param::kTurnDeg, 0.0}},
                           "Buttons");
    const auto last = Bounds(guide);
    EXPECT_NEAR(last.min.x, 12.5, 1e-3); // On the tube with a radius of 12.5 mm
    EXPECT_NEAR(last.max.x, 12.5 + 7.62, 1e-3);
    EXPECT_NEAR(0.5 * (last.min.z + last.max.z), -290.0, 1e-3);
    EXPECT_NEAR(last.max.z - last.min.z, 9.525, 1e-3);
    EXPECT_NEAR(0.5 * (Bounds(guide + ".button2").min.z + Bounds(guide + ".button2").max.z), -140.0, 1e-3);

    const auto design = document::RocketsOf(session.ListFeatures()).front().design;
    ASSERT_EQ(design.buttons.size(), 2U);
    EXPECT_EQ(design.lugs.size(), 1U);
    EXPECT_NEAR(design.buttons[0].position, 0.29, 1e-9);
    EXPECT_NEAR(design.buttons[1].position, 0.14, 1e-9);
    EXPECT_NEAR(session.GetBodyVolume(guide).value, 1.0e9 * design.buttons[0].Volume(), 0.01);

    const auto refused = [&](std::map<std::string, double> values, const std::string& reason) {
        values[param::kKind] = 1.0;
        const auto result = Try(FeatureType::RocketLug, tube, std::move(values));
        EXPECT_FALSE(result.ok) << reason;
        EXPECT_NE(result.error.find(reason), std::string::npos) << result.error;
    };
    refused({{param::kSpacing, 230.0}}, "do not lie on the tube");
    refused({{param::kSpacing, 5.0}}, "lie in each other");
    refused({{param::kInnerDiameter, 10.0}}, "narrower than its rim");
    refused({{param::kBaseThickness, 5.0}}, "room for the rail");
    refused({{param::kCount, 9.0}}, "1 to 6");
}

TEST_F(RocketPartTest, PartsThatDoNotFitAreRefused) {
    EXPECT_FALSE(Try(FeatureType::RocketTube, {}, {}).ok);
    AddRocket();
    const auto count = session.ListFeatures().size();
    const auto refused = [&](FeatureType type, const std::string& joins, std::map<std::string, double> values,
                             const std::string& reason) {
        const auto result = Try(type, joins, std::move(values));
        EXPECT_FALSE(result.ok) << reason;
        EXPECT_NE(result.error.find(reason), std::string::npos) << result.error;
    };
    refused(FeatureType::RocketTube, nose, {}, "follows this one already");
    refused(FeatureType::RocketFins, nose, {}, "Select a body tube");
    refused(FeatureType::RocketFins, tube, {{param::kRootChord, 300.0}}, "do not fit");
    refused(FeatureType::RocketFins, tube, {{param::kCount, 0.0}}, "1 to 12");
    refused(FeatureType::RocketMotorMount, tube, {}, "already");
    refused(FeatureType::RocketLug, tube, {{param::kOffset, 240.0}}, "does not lie");
    refused(FeatureType::RocketLoad, tube, {{param::kOffset, 230.0}}, "does not lie");
    refused(FeatureType::RocketTransition, tube, {{param::kMaterial, 99.0}}, "Unknown material");
    refused(FeatureType::RocketNose, {}, {{param::kKind, 5.0}, {param::kShapeParameter, 1.0}}, "between 0 and 0.333");
    refused(FeatureType::RocketNose, {}, {{param::kFitWall, 13.0}}, "shoulder");
    EXPECT_EQ(session.ListFeatures().size(), count);
}

TEST_F(RocketPartTest, SideBoostersStandAroundTheTube) {
    AddRocket();
    const std::map<std::string, double> place{{param::kCount, 3.0},  {param::kOffset, 100.0}, {param::kGap, 2.0},
                                              {param::kDiameter, 22.0}, {param::kLength, 40.0},  {param::kTurnDeg, 90.0}};
    const auto tip = Add(FeatureType::RocketNose, tube, place, "Boosters");
    const auto side = Add(FeatureType::RocketTube, tip, {{param::kLength, 110.0}}, "Side tube");
    Add(FeatureType::RocketFins, side, {{param::kCount, 1.0}}, "Side fins");
    Add(FeatureType::RocketMotorMount, side, {{param::kLength, 70.0}}, "Side mount");
    Add(FeatureType::RocketLoad, side, {{param::kMass, 2.0}, {param::kCanopy, 200.0}}, "Side parachute");

    // The first one stands at a right angle, the others a third of a turn further.
    const auto first = Bounds(side);
    EXPECT_NEAR(0.5 * (first.min.x + first.max.x), 0.0, 0.1);
    EXPECT_NEAR(0.5 * (first.min.y + first.max.y), 12.5 + 2.0 + 11.0, 0.1);
    const auto second = Bounds(side + ".side2");
    EXPECT_NEAR(0.5 * (second.min.x + second.max.x), -25.5 * std::sin(2.0 * kPi / 3.0), 0.1);
    EXPECT_NEAR(second.min.z, first.min.z, 1e-6);
    EXPECT_NEAR(Bounds(tube).max.z - Bounds(tip + ".side3").max.z, 100.0, 0.1);

    const auto rocket = document::RocketsOf(session.ListFeatures()).front();
    EXPECT_TRUE(rocket.design.Problems().empty());
    ASSERT_EQ(rocket.design.sides.size(), 1U);
    const auto& group = rocket.design.sides[0];
    EXPECT_EQ(group.name, "Boosters");
    EXPECT_EQ(group.count, 3);
    EXPECT_TRUE(group.dropsOff);
    EXPECT_NEAR(group.position, 0.18, 1e-9);
    EXPECT_NEAR(group.distance, 0.0255, 1e-9);
    EXPECT_NEAR(group.design.MountOf(0).aftPosition, 0.155, 1e-9);
    EXPECT_EQ(rocket.design.fins.size(), 1U);
    EXPECT_EQ(group.design.fins.size(), 1U);
    EXPECT_EQ(rocket.featureSides, (std::vector<int>{-1, -1, -1, -1, -1, -1, 0, 0, 0, 0, 0}));
    // The parachutes of the boosters leave with them.
    EXPECT_EQ(rocket.parachutes.size(), 4U);
    EXPECT_NEAR(rocket.ParachuteDragArea(), 0.8 * kPi / 4.0 * 0.3 * 0.3, 1e-9);
    // A part can be picked on any of the copies.
    const auto joint = document::RocketJointOf(session.ListFeatures(), side + ".side2");
    ASSERT_TRUE(joint);
    EXPECT_TRUE(joint->isBeside);
}

TEST_F(RocketPartTest, FinsKnowTheStiffnessOfTheirMaterial) {
    AddRocket();
    const auto fins = [this] { return document::RocketsOf(session.ListFeatures()).front().design.fins.back(); };
    EXPECT_DOUBLE_EQ(fins().shearModulus, 138.0e6); // Balsa
    Add(FeatureType::RocketFins, tube, {{param::kMaterial, rocketry::kPlywood}, {param::kDensity, 700.0}});
    EXPECT_DOUBLE_EQ(fins().shearModulus, 620.0e6);
    // Far too heavy for balsa, so it is something else.
    Add(FeatureType::RocketFins, tube, {{param::kDensity, 1850.0}});
    EXPECT_DOUBLE_EQ(fins().shearModulus, 0.0);
    Add(FeatureType::RocketFins, tube, {{param::kMaterial, rocketry::kCardboard}});
    EXPECT_DOUBLE_EQ(fins().shearModulus, 0.0);
}

TEST_F(RocketPartTest, TubesKnowTheStrengthOfTheirMaterial) {
    AddRocket();
    const auto last = [this] { return document::RocketsOf(session.ListFeatures()).front().design.body.back(); };
    const std::string glass = Add(FeatureType::RocketTube, tube, {{param::kMaterial, 8}}); // Fiberglass
    EXPECT_DOUBLE_EQ(last().youngsModulus, 25.0e9);
    EXPECT_DOUBLE_EQ(last().crushStrength, 425.0e6);
    Add(FeatureType::RocketTube, glass);
    EXPECT_DOUBLE_EQ(last().youngsModulus, 2.0e9); // Cardboard
    EXPECT_DOUBLE_EQ(last().crushStrength, 11.0e6);
}

TEST_F(RocketPartTest, OutsideIsTheFilledRocketWithItsFins) {
    AddRocket();
    const auto outside = [this]() { return document::OutsideOf(document::RocketsOf(session.ListFeatures()).front()); };
    const auto alone = outside();
    ASSERT_TRUE(alone) << alone.error;
    const auto box = KernelAdapter::ComputeBoundingBox(alone.value).value;
    EXPECT_NEAR(box.max.z, Bounds(nose).max.z, 0.05);
    EXPECT_NEAR(box.min.z, -335.0, 0.05); // The tips of the fins
    EXPECT_NEAR(box.max.x, std::sqrt(12.5 * 12.5 - 1.0) + 35.0, 0.05);
    // Slices just below the front of the tube and through the fins
    const double disc = kPi * 12.5 * 12.5;
    const auto area = [&](const kernel::Shape& shape, double z) { return SlicedVolume(shape, z - 0.05, z + 0.05) / 0.1; };
    EXPECT_NEAR(area(alone.value, -100.0), disc, 0.5);
    EXPECT_GT(area(alone.value, -310.0), disc + 3 * 2.0 * 20.0);

    const auto tip = Add(FeatureType::RocketNose, tube,
                         {{param::kCount, 2.0}, {param::kOffset, 60.0}, {param::kGap, 2.0}, {param::kDiameter, 20.0}, {param::kLength, 40.0}},
                         "Boosters");
    Add(FeatureType::RocketTube, tip, {{param::kLength, 110.0}}, "Side tube");
    const auto more = outside();
    ASSERT_TRUE(more) << more.error;
    EXPECT_NEAR(area(more.value, -220.0), disc + 2.0 * kPi * 100.0, 1.0);
}

TEST_F(RocketPartTest, SideBoostersThatDoNotFitAreRefused) {
    AddRocket();
    const auto refused = [&](const std::string& joins, std::map<std::string, double> values) {
        values.emplace(param::kDiameter, 20.0);
        values.emplace(param::kLength, 40.0);
        return !Try(FeatureType::RocketNose, joins, values).ok;
    };
    EXPECT_TRUE(refused(tube, {{param::kCount, 1.0}}));
    EXPECT_TRUE(refused(tube, {{param::kCount, 9.0}}));
    EXPECT_TRUE(refused(tube, {{param::kCount, 8.0}})); // They touch each other.
    EXPECT_TRUE(refused(tube, {{param::kOffset, -100.0}}));
    EXPECT_TRUE(refused(tube, {{param::kOffset, 260.0}}));
    EXPECT_TRUE(refused(tube, {{param::kGap, -1.0}}));
    EXPECT_TRUE(refused(nose, {}));
    const auto tip = Add(FeatureType::RocketNose, tube, {{param::kDiameter, 20.0}, {param::kLength, 40.0}, {param::kStaysOn, 1.0}});
    const auto side = Add(FeatureType::RocketTube, tip, {{param::kLength, 110.0}});
    EXPECT_TRUE(refused(side, {}));
    EXPECT_FALSE(Try(FeatureType::RocketTube, side, {{param::kLength, 50.0}, {param::kNewStage, 1.0}}).ok);
    EXPECT_FALSE(document::RocketsOf(session.ListFeatures()).front().design.sides[0].dropsOff);
    // The rocket itself goes on behind its own tube.
    EXPECT_TRUE(Try(FeatureType::RocketTube, tube, {{param::kLength, 50.0}}).ok);
}

TEST_F(RocketPartTest, ANewStageTakesItsPartsAlong) {
    AddRocket();
    const auto booster = Add(FeatureType::RocketTube, tube, {{param::kLength, 100.0}, {param::kNewStage, 1.0}}, "Booster");
    Add(FeatureType::RocketFins, booster, {}, "Booster fins");
    Add(FeatureType::RocketMotorMount, booster, {{param::kLength, 70.0}}, "Booster mount");
    Add(FeatureType::RocketLoad, booster, {{param::kMass, 3.0}, {param::kCanopy, 200.0}}, "Booster parachute");
    EXPECT_FALSE(Try(FeatureType::RocketMotorMount, booster, {}).ok);
    const auto rocket = document::RocketsOf(session.ListFeatures()).front();
    const auto& design = rocket.design;
    EXPECT_TRUE(design.Problems().empty());
    ASSERT_EQ(design.StageCount(), 2);
    EXPECT_NEAR(design.MountOf(0).aftPosition, 0.335, 1e-9);
    EXPECT_NEAR(design.MountOf(1).aftPosition, 0.435, 1e-9);
    ASSERT_EQ(design.fins.size(), 2U);
    EXPECT_EQ(design.fins[1].stage, 1);
    EXPECT_EQ(rocket.featureStages, (std::vector<int>{0, 0, 0, 0, 0, 0, 1, 1, 1, 1}));
    // Only the parachute in the top stage brings the top stage down.
    EXPECT_NEAR(rocket.ParachuteDragArea(), 0.8 * kPi / 4.0 * 0.3 * 0.3, 1e-9);
    // The rocket that is left weighs what it did without the booster.
    ASSERT_TRUE(session.SetSuppressed(FeatureNamed("Booster"), true).ok);
    const auto alone = document::RocketsOf(session.ListFeatures()).front().design;
    EXPECT_NEAR(rocketry::StageMass(design, 0).mass, rocketry::EmptyMass(alone).mass, 1e-12);
}

TEST_F(RocketPartTest, MotorTubesStandSideBySide) {
    nose = Add(FeatureType::RocketNose, {}, {{param::kDiameter, 70.0}}, "Nose");
    tube = Add(FeatureType::RocketTube, nose, {{param::kLength, 250.0}}, "Tube");
    for (int count = 1; count <= 7; ++count) {
        SCOPED_TRACE(count);
        const auto mount = Add(FeatureType::RocketMotorMount, tube, {{param::kMotorTubes, count}, {param::kMaterial, 0.0},
                                                                    {param::kRingMaterial, 0.0}}, "Mount");
        const auto design = document::RocketsOf(session.ListFeatures()).front().design;
        EXPECT_EQ(design.MountOf(0).count, count);
        double volume = 0.0;
        int bodies = 0;
        for (const auto& body : session.ListBodies()) {
            if (body.id == mount || body.id.starts_with(mount + ".")) {
                ++bodies;
                const auto shape = session.GetBodyShape(body.id);
                ASSERT_TRUE(shape);
                volume += KernelAdapter::ComputeVolume(shape.value).value;
            }
        }
        EXPECT_EQ(bodies, count + 2);
        // The weight is that of the shapes.
        double mass = 0.0;
        for (const auto& item : design.masses) {
            mass += item.name.starts_with("Mount") ? item.mass : 0.0;
        }
        EXPECT_NEAR(mass, 1.0e-9 * volume * rocketry::RocketMaterials().front().density, 1e-4 * mass);
        ASSERT_TRUE(session.RemoveFeature(FeatureNamed("Mount")).ok);
    }
    const auto wide = Try(FeatureType::RocketMotorMount, tube, {{param::kMotorTubes, 5.0}, {param::kInnerDiameter, 29.0}});
    EXPECT_NE(wide.error.find("side by side"), std::string::npos) << wide.error;
    EXPECT_FALSE(Try(FeatureType::RocketMotorMount, tube, {{param::kMotorTubes, 8.0}}).ok);
}

TEST_F(RocketPartTest, SuppressedPartsAreLeftOut) {
    AddRocket();
    ASSERT_TRUE(session.SetSuppressed(FeatureNamed("Fins"), true).ok);
    EXPECT_TRUE(document::RocketsOf(session.ListFeatures()).front().design.fins.empty());
}

TEST_F(RocketPartTest, SavedRocketOpensTheSame) {
    AddRocket();
    const auto text = document::SerializeDocument(session.ExportState());
    ASSERT_TRUE(text) << text.error;
    const auto state = document::ParseDocument(text.value);
    ASSERT_TRUE(state) << state.error;
    DocumentSession other;
    ASSERT_TRUE(other.LoadState(state.value).ok);
    EXPECT_EQ(other.ListBodies().size(), session.ListBodies().size());
    EXPECT_DOUBLE_EQ(rocketry::EmptyMass(document::RocketsOf(other.ListFeatures()).front().design).mass,
                     rocketry::EmptyMass(document::RocketsOf(session.ListFeatures()).front().design).mass);
}

TEST_F(RocketPartTest, TwoRocketsStayApart) {
    AddRocket();
    FeatureNode f;
    f.type = FeatureType::RocketNose;
    f.name = "Second";
    f.origin = {200.0, 0.0, 50.0};
    const auto made = session.AddFeature(f);
    ASSERT_TRUE(made.ok) << made.error;
    const auto second = Add(FeatureType::RocketTube, made.affectedBodyIds.front());
    EXPECT_NEAR(Bounds(second).max.z, -30.0, 1e-3);
    EXPECT_NEAR(Bounds(second).max.x, 212.5, 1e-3);
    const auto rockets = document::RocketsOf(session.ListFeatures());
    ASSERT_EQ(rockets.size(), 2U);
    EXPECT_EQ(rockets[1].name, "Second");
    // Without a motor mount, the motor sits in the tube.
    EXPECT_NEAR(rockets[1].design.MountOf(0).diameter, 0.024, 1e-9);
    EXPECT_NEAR(rockets[1].design.MountOf(0).aftPosition, 0.33, 1e-9);
}

TEST_F(RocketPartTest, JointSaysWhatANewPartTakesOver) {
    AddRocket();
    const auto features = session.ListFeatures();
    const auto joint = document::RocketJointOf(features, tube);
    ASSERT_TRUE(joint);
    EXPECT_TRUE(joint->isTube);
    EXPECT_TRUE(joint->isLast);
    EXPECT_NEAR(joint->innerDiameter, 24.0, 1e-9);
    EXPECT_FALSE(document::RocketJointOf(features, nose)->isLast);
    EXPECT_FALSE(document::RocketJointOf(features, "body_99"));
}

TEST(Recovery, DescentSpeedBalancesWeightAndDrag) {
    const double speed = rocketry::DescentSpeed(0.1, 0.45, 0.8);
    const double drag = 0.5 * 1.225 * speed * speed * 0.8 * kPi / 4.0 * 0.45 * 0.45;
    EXPECT_NEAR(drag, 0.1 * 9.80665, 1e-9);
    EXPECT_EQ(rocketry::DescentSpeed(0.1, 0.0, 0.8), 0.0);
}

TEST(FlightSetup, KeepsTheMotorExactly) {
    rocketry::FlightSetup setup;
    setup.railLength = 1.8;
    setup.siteHeight = 1234.5;
    setup.windSpeed = 4.5;
    setup.windFrom = 270.0;
    setup.railTilt = 5.0;
    setup.railDirection = 90.0;
    setup.ejectionDelay = 0.0;
    rocketry::Motor motor;
    motor.name = "C6 test";
    motor.manufacturer = "Some Maker";
    motor.diameter = 0.018;
    motor.length = 0.07;
    motor.propellantMass = 0.0108;
    motor.totalMass = 0.0241;
    motor.delays = {3.0, 5.0, 7.0};
    motor.curve = {{0.0, 0.0}, {0.2, 14.09}, {1.0 / 3.0, 5.0}, {1.86, 0.0}};
    setup.motor = motor;
    const auto read = rocketry::ReadFlightSetup(rocketry::WriteFlightSetup(setup));
    EXPECT_DOUBLE_EQ(read.railLength, 1.8);
    EXPECT_DOUBLE_EQ(read.siteHeight, 1234.5);
    EXPECT_DOUBLE_EQ(read.windSpeed, 4.5);
    EXPECT_DOUBLE_EQ(read.windFrom, 270.0);
    EXPECT_DOUBLE_EQ(read.railTilt, 5.0);
    EXPECT_DOUBLE_EQ(read.railDirection, 90.0);
    EXPECT_EQ(read.ejectionDelay, 0.0);
    ASSERT_TRUE(read.motor);
    EXPECT_EQ(read.motor->name, "C6_test");
    EXPECT_EQ(read.motor->manufacturer, "Some Maker");
    EXPECT_EQ(read.motor->delays, motor.delays);
    EXPECT_DOUBLE_EQ(read.motor->TotalImpulse(), motor.TotalImpulse());
    EXPECT_DOUBLE_EQ(read.motor->diameter, 0.018);
}

TEST(FlightSetup, KeepsTheMotorsOfAllStages) {
    rocketry::Motor motor;
    motor.name = "First";
    motor.diameter = 0.018;
    motor.length = 0.07;
    motor.propellantMass = 0.01;
    motor.totalMass = 0.02;
    motor.curve = {{0.0, 0.0}, {0.2, 14.0}, {1.0, 0.0}};
    rocketry::FlightSetup setup;
    setup.BoosterOf(3).motor = motor;
    setup.BoosterOf(3).dropDelay = 0.5;
    setup.BoosterOf(1).lightDelay = 1.5;
    auto read = rocketry::ReadFlightSetup(rocketry::WriteFlightSetup(setup));
    EXPECT_FALSE(read.motor);
    EXPECT_EQ(read.MotorOf(1), nullptr);
    EXPECT_EQ(read.MotorOf(2), nullptr);
    ASSERT_NE(read.MotorOf(3), nullptr);
    EXPECT_EQ(read.MotorOf(3)->name, "First");
    EXPECT_EQ(read.MotorOf(4), nullptr);
    EXPECT_DOUBLE_EQ(read.boosters[2].dropDelay, 0.5);
    EXPECT_DOUBLE_EQ(read.boosters[0].lightDelay, 1.5);
    EXPECT_FALSE(read.Plan(1));

    motor.name = "Top";
    setup.motor = motor;
    motor.name = "Second";
    setup.BoosterOf(1).motor = motor;
    read = rocketry::ReadFlightSetup(rocketry::WriteFlightSetup(setup));
    ASSERT_NE(read.MotorOf(0), nullptr);
    EXPECT_EQ(read.MotorOf(0)->name, "Top");
    ASSERT_NE(read.MotorOf(1), nullptr);
    EXPECT_EQ(read.MotorOf(1)->name, "Second");
    EXPECT_FALSE(read.Plan(3)); // The third one has none.
    const auto plan = read.Plan(2);
    ASSERT_TRUE(plan);
    EXPECT_DOUBLE_EQ(plan->boosters.front().lightDelay, 1.5);
}

TEST(FlightSetup, KeepsTheMotorsOfSideBoosters) {
    rocketry::Motor motor;
    motor.name = "Side";
    motor.diameter = 0.018;
    motor.length = 0.07;
    motor.propellantMass = 0.01;
    motor.totalMass = 0.02;
    motor.curve = {{0.0, 0.0}, {0.2, 14.0}, {1.0, 0.0}};
    rocketry::FlightSetup setup;
    setup.SideOf(1).motor = motor;
    setup.SideOf(1).lightDelay = 0.5;
    auto read = rocketry::ReadFlightSetup(rocketry::WriteFlightSetup(setup));
    EXPECT_FALSE(read.motor);
    EXPECT_EQ(read.SideMotor(0), nullptr);
    ASSERT_NE(read.SideMotor(1), nullptr);
    EXPECT_EQ(read.SideMotor(1)->name, "Side");
    EXPECT_DOUBLE_EQ(read.SideOf(1).lightDelay, 0.5);

    motor.name = "Top";
    setup.motor = motor;
    motor.name = "Booster";
    setup.BoosterOf(1).motor = motor;
    read = rocketry::ReadFlightSetup(rocketry::WriteFlightSetup(setup));
    ASSERT_NE(read.MotorOf(1), nullptr);
    EXPECT_EQ(read.MotorOf(1)->name, "Booster");
    ASSERT_NE(read.SideMotor(1), nullptr);
    EXPECT_EQ(read.SideMotor(1)->name, "Side");
}

TEST(FlightSetup, DamagedTextGivesTheUsualValues) {
    for (const char* text : {"", "; rail x\n; site", "; rail -2\nC6 what", "rail 5"}) {
        const auto read = rocketry::ReadFlightSetup(text);
        EXPECT_DOUBLE_EQ(read.railLength, 1.0) << text;
        EXPECT_FALSE(read.motor) << text;
        EXPECT_FALSE(read.ejectionDelay) << text;
    }
}

TEST(PartsCatalog, ReadsQuotesAndReportsBadLines) {
    const auto read = rocketry::ReadPartsCatalog(
        "kind,maker,number,description,shape,length,fore,aft,wall,a,b,c,d,density,mass\r\n"
        "nose,Maker,\"N-1, 22\",\"Nose, 2.5\"\" long\",1,63.5,0,25,1.5,0,12,0,23.9,1050,6\r\n"
        "nose,Maker,short\n"
        "nose,Maker,N,bad shape,6,1,0,1,0,0,0,0,0,1,0\n"
        "tube,Maker,T,bad number,0,x,1,1,0,0,0,0,0,1,0\n"
        "parachute,Maker,P,Chute,0,0,300,0.8,0,0,0,0,0,0,5\n");
    ASSERT_EQ(read.parts.size(), 2U);
    EXPECT_EQ(read.problems.size(), 3U);
    const auto& nose = read.parts[0];
    EXPECT_EQ(nose.number, "N-1, 22");
    EXPECT_EQ(nose.description, "Nose, 2.5\" long");
    EXPECT_EQ(nose.shape, rocketry::NoseShape::Ogive);
    EXPECT_DOUBLE_EQ(nose.length, 0.0635);
    EXPECT_DOUBLE_EQ(nose.aftShoulderDiameter, 0.0239);
    EXPECT_DOUBLE_EQ(nose.mass, 0.006);
    EXPECT_DOUBLE_EQ(read.parts[1].dragCoefficient, 0.8);
    EXPECT_DOUBLE_EQ(read.parts[1].foreDiameter, 0.3);
}

} // namespace
