// The hobby parts of the library: their tables, their shapes, and what they weigh.
#include "spark3d/document/bill_of_materials.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/generators/library.hpp"
#include "spark3d/hobby/hobby_parts.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace spark3d::generators;
using spark3d::kernel::KernelAdapter;
namespace hobby = spark3d::hobby;

std::vector<LibraryItem> AllBought() {
    std::vector<LibraryItem> all;
    for (const auto& family : LibraryFamilies()) {
        for (const auto& size : family.sizes) {
            if (size.bought) {
                all.push_back({family.id, size.name, size.lengths.empty() ? 0.0 : size.lengths.front()});
            }
        }
    }
    return all;
}

spark3d::kernel::BoundingBox BoxOf(const LibraryItem& item) {
    const auto part = MakeLibraryPart(item);
    EXPECT_TRUE(part) << item.size << ": " << part.error;
    return part ? KernelAdapter::ComputeBoundingBox(part.value).value : spark3d::kernel::BoundingBox{};
}

TEST(HobbyPartsTest, EveryOneIsAGoodSolidAndSaysWhereItsValuesComeFrom) {
    const auto all = AllBought();
    EXPECT_EQ(all.size(), hobby::Motors().size() + hobby::GearMotors().size() + hobby::Propellers().size() + hobby::Tubes().size() + hobby::Servos().size() + hobby::SpeedControllers().size() +
                              hobby::Batteries().size() + hobby::PowerPlugs().size() + hobby::Boards().size());
    for (const auto& item : all) {
        const auto& bought = *FindLibrarySize(item)->bought;
        EXPECT_FALSE(bought.maker.empty()) << item.size;
        EXPECT_FALSE(bought.number.empty()) << item.size;
        EXPECT_FALSE(bought.about.empty()) << item.size;
        EXPECT_TRUE(bought.link.starts_with("https://")) << item.size;
        const auto part = MakeLibraryPart(item);
        ASSERT_TRUE(part) << item.size << ": " << part.error;
        EXPECT_TRUE(KernelAdapter::Validate(part.value).isValid) << item.size;
        EXPECT_EQ(spark3d::kernel::SolidsIn(part.value).size(), 1U) << item.size;
        // Gear motors lie around their shaft, and the blades of a propeller go lower than its hub.
        if (item.family.find("gear-motor") == std::string::npos && item.family.find("propeller") == std::string::npos) {
            EXPECT_NEAR(KernelAdapter::ComputeBoundingBox(part.value).value.min.z, 0.0, 0.01) << item.size;
        }
    }
}

TEST(HobbyPartsTest, NoNameIsThereTwice) {
    std::set<std::string> ids;
    for (const auto& item : AllBought()) {
        EXPECT_TRUE(ids.insert(LibraryKey(item)).second) << LibraryKey(item);
        const auto read = ReadLibraryKey(LibraryKey(item)).value_or(LibraryItem{});
        EXPECT_EQ(read.size, item.size);
        EXPECT_EQ(read.family, item.family);
    }
}

// A slip of a digit in a table shows here: packs and motors are never much lighter or heavier than others.
TEST(HobbyPartsTest, WeightsFitTheSizes) {
    for (const auto& item : AllBought()) {
        const double grams = 1000.0 * WeightFromMaker(item);
        if (grams <= 0.0) {
            continue;
        }
        const auto volume = KernelAdapter::ComputeVolume(MakeLibraryPart(item).value);
        const double density = grams / (volume.value * 1.0e-3); // g/cm3
        EXPECT_GT(density, 0.5) << item.size;
        EXPECT_LT(density, 7.0) << item.size;
    }
}

TEST(HobbyPartsTest, ValuesOfMotorsAndBatteriesAreSensible) {
    for (const auto& motor : hobby::Motors()) {
        EXPECT_GT(motor.turnsPerVolt, 100.0) << motor.product.model;
        EXPECT_LE(motor.leastCells, motor.mostCells) << motor.product.model;
        if (motor.maxPowerW && motor.maxCurrentA) { // Power is current times voltage.
            const double volts = *motor.maxPowerW / *motor.maxCurrentA;
            EXPECT_GT(volts, 3.0 * std::min(2, motor.leastCells)) << motor.product.model;
            EXPECT_LT(volts, 4.6 * motor.mostCells) << motor.product.model;
        }
        if (motor.resistanceOhm) {
            EXPECT_GT(*motor.resistanceOhm, 0.01) << motor.product.model;
            EXPECT_LT(*motor.resistanceOhm, 0.5) << motor.product.model;
        }
    }
    for (const auto& battery : hobby::Batteries()) { // In Wh/kg
        const double energy = battery.capacityMah * 1.0e-3 * battery.series * hobby::VoltagesOf(battery.chemistry).nominal;
        const double perKg = energy / (battery.product.weightG.value_or(0.0) * 1.0e-3);
        EXPECT_GT(perKg, 100.0) << battery.product.model;
        EXPECT_LT(perKg, 300.0) << battery.product.model;
    }
}

TEST(HobbyPartsTest, SizesAreThoseOfTheMakers) {
    const auto motor = BoxOf({"hobby-drone-motor-iflight", "XING2 2207 1855KV"});
    EXPECT_NEAR(motor.SizeX(), 29.08, 0.02);
    EXPECT_NEAR(motor.SizeZ(), 32.6, 0.02); // With the shaft
    const auto pack = BoxOf({"hobby-battery-tattu", "R-Line V6 1300mAh 6S 160C"});
    EXPECT_NEAR(pack.SizeX(), 78.0, 0.02);
    EXPECT_NEAR(pack.SizeY(), 39.5, 0.02);
    EXPECT_NEAR(pack.SizeZ(), 33.0, 0.02);
    const auto servo = BoxOf({"hobby-servo-hitec", "HS-422"});
    EXPECT_NEAR(servo.SizeX(), 55.0, 0.02); // Over its ears
    EXPECT_NEAR(servo.SizeY(), 19.8, 0.02);
    const auto board = BoxOf({"hobby-flight-controller-speedybee", "F405 V4"});
    EXPECT_NEAR(board.SizeX(), 41.6, 0.02);
    EXPECT_NEAR(board.SizeZ(), 7.8, 0.02);
}

TEST(HobbyPartsTest, PropellersPullUpWhenTheyTurnCounterclockwise) {
    for (const auto& propeller : hobby::Propellers()) {
        const LibraryItem item{"hobby-propeller-" + std::string(propeller.product.maker == "APC" ? "apc" : "gemfan"), std::string(propeller.product.model)};
        const auto part = MakeLibraryPart(item);
        ASSERT_TRUE(part) << item.size << ": " << part.error;
        const double radius = 12.7 * propeller.diameterIn;
        EXPECT_NEAR(KernelAdapter::ComputeBoundingBox(part.value).value.max.x, radius, 0.02 * radius) << item.size;
        // Along +X, the edge towards +Y goes first. It has to be the higher one.
        const auto half = [&](double from) {
            const auto box = KernelAdapter::MakeBox(0.1 * radius, 0.2 * radius, 200.0, {0.7 * radius, from, -100.0});
            return KernelAdapter::ComputeBoundingBox(KernelAdapter::Boolean(part.value, box.value, spark3d::kernel::BooleanOp::Common).value).value;
        };
        EXPECT_GT(half(0.0).max.z, half(-0.2 * radius).max.z) << item.size;
    }
}

TEST(HobbyPartsTest, ATubeWeighsAsMuchAsItsLength) {
    spark3d::document::ComponentLibrary parts;
    const auto tube = parts.Load("library:hobby-carbon-tube-easy-composites?size=4 mm pultruded&length=250");
    ASSERT_TRUE(tube);
    EXPECT_NEAR(tube->weighedKg, 0.0079 * 0.25, 1.0e-9);
    EXPECT_NEAR(BoxOf({"hobby-carbon-tube-easy-composites", "4 mm pultruded", 250.0}).SizeZ(), 250.0, 0.01);
}

TEST(HobbyPartsTest, TheWeightOfTheMakerCountsInThePartsList) {
    spark3d::document::ComponentLibrary parts;
    const auto servo = parts.Load("library:hobby-servo-hitec?size=HS-422");
    EXPECT_NEAR(servo->weighedKg, 0.0455, 1.0e-9);
    EXPECT_NEAR(spark3d::document::DensityOfPart(*servo, 1000.0) * servo->ownVolume * 1.0e-9, 0.0455, 1.0e-9);
    const auto screw = parts.Load("library:iso-4017?size=M8&length=30");
    EXPECT_EQ(spark3d::document::DensityOfPart(*screw, 7850.0), 7850.0);

    spark3d::document::DocumentSession session;
    spark3d::document::FeatureNode placed;
    placed.type = spark3d::document::FeatureType::Component;
    placed.componentFile = "library:hobby-servo-hitec?size=HS-422";
    placed.component = servo;
    const auto added = session.AddFeature(placed);
    ASSERT_TRUE(added.ok) << added.error;
    const auto lines = spark3d::document::BillOfMaterials(session, "Generic", "Generic", [](const std::string&, const auto*) { return 1000.0; });
    ASSERT_EQ(lines.size(), 1U);
    EXPECT_NEAR(lines.front().massKg, 0.0455, 1.0e-9);
    EXPECT_EQ(lines.front().name, "Servo Hitec HS-422");
    EXPECT_EQ(lines.front().partNumber, "HS-422");
    EXPECT_EQ(spark3d::document::TextOf(lines.front().properties, "Vendor"), "Hitec");
    EXPECT_EQ(lines.front().description, "Servo, 3.9 kg cm and 0.16 s for 60 degrees at 6 V, resin gears");
}

} // namespace
