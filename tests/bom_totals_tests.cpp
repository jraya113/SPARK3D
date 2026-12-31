#include "spark3d/document/bom_totals.hpp"
#include "spark3d/document/cut_list.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/mirror_symmetry.hpp"

#include <gtest/gtest.h>

#include <map>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace spark3d::document;
using spark3d::kernel::KernelAdapter;

std::string Read(const std::string& text) {
    const auto money = MoneyIn(text);
    return money ? TextOf(*money) : "nothing";
}

BomLine Part(const std::string& name, int count, double massKg) {
    BomLine line;
    line.name = name;
    line.file = name + ".SPARK";
    line.count = count;
    line.massKg = line.ownMassKg = massKg;
    line.volume = line.ownVolume = 1000.0;
    return line;
}

TEST(BomTotalsTest, CostsAreReadAsPeopleWriteThem) {
    EXPECT_EQ(Read("12.5"), "12.50");
    EXPECT_EQ(Read("$1,234.50"), "$1234.50");
    EXPECT_EQ(Read("1.234,50 €"), "1234.50 €");
    EXPECT_EQ(Read("12,50 EUR"), "12.50 EUR");
    EXPECT_EQ(Read("USD 3"), "USD 3.00");
    EXPECT_EQ(Read("1,234"), "1234.00");
    EXPECT_EQ(Read("0,125"), "0.13");
    EXPECT_EQ(Read("1,234,567"), "1234567.00");
    EXPECT_EQ(Read("$.50"), "$0.50");
    EXPECT_EQ(Read(""), "nothing");
    EXPECT_EQ(Read("on request"), "nothing");
    EXPECT_EQ(Read("10 for 3"), "nothing"); // Nobody can know which one is meant.
    EXPECT_EQ(Read("-4"), "nothing");
}

TEST(BomTotalsTest, MassesAreReadWithTheirUnits) {
    EXPECT_NEAR(MassKgIn("0.85").value_or(0), 0.85, 1e-12);
    EXPECT_NEAR(MassKgIn("850 g").value_or(0), 0.85, 1e-12);
    EXPECT_NEAR(MassKgIn("0,85 kg").value_or(0), 0.85, 1e-12);
    EXPECT_NEAR(MassKgIn("2 lb").value_or(0), 0.90718474, 1e-12);
    EXPECT_NEAR(MassKgIn("16 oz").value_or(0), 0.45359237, 1e-12);
    EXPECT_FALSE(MassKgIn("heavy"));
    EXPECT_FALSE(MassKgIn("3 mm"));
}

TEST(BomTotalsTest, CostsAddUpThroughTheLevels) {
    auto drone = Part("drone", 2, 0.0);
    drone.children = {Part("motor", 4, 0.03), Part("frame", 1, 0.2)};
    const auto battery = Part("battery", 3, 0.39);
    BomSettings settings;
    EXPECT_EQ(CostColumn(settings), nullptr);
    settings.columns = {"Vendor", "Total Cost", "Unit Price"};
    ASSERT_NE(CostColumn(settings), nullptr);
    const std::string column = *CostColumn(settings);
    EXPECT_EQ(column, "Unit Price");
    settings.SetCell(drone.children[0], column, "$10");
    settings.SetCell(battery, column, "20.25"); // Without a currency it has the only one there is.

    const auto rows = BomRows({drone, battery}, settings, BomView::Structured);
    auto cost = TotalCost(rows, settings, column);
    EXPECT_EQ(TextOf(cost.sum), "$140.75"); // 2 x 4 x 10 + 3 x 20.25
    EXPECT_EQ(cost.without, 1);             // The frame
    const auto single = BomRows({drone, battery}, settings, BomView::PartsOnly);
    EXPECT_EQ(TextOf(TotalCost(single, settings, column).sum), "$140.75");

    settings.SetCell(drone, column, "$100"); // The price of the whole counts, not that of its parts.
    cost = TotalCost(rows, settings, column);
    EXPECT_EQ(TextOf(cost.sum), "$260.75");
    EXPECT_EQ(cost.without, 0);

    settings.SetCell(battery, column, "20 EUR"); // Nobody told the program the exchange rate.
    EXPECT_EQ(TextOf(TotalCost(rows, settings, column).sum), "60.00 EUR + $200.00");
}

TEST(BomTotalsTest, ATypedMassReplacesTheOneOfTheShape) {
    auto drone = Part("drone", 1, 0.0);
    drone.children = {Part("battery", 2, 0.39)};
    BomSettings settings;
    settings.SetCell(drone.children[0], kMassCell, "0.85");
    for (const auto view : {BomView::Structured, BomView::PartsOnly, BomView::Model}) {
        EXPECT_NEAR(TotalMassKg(BomRows({drone}, settings, view)), 1.7, 1e-12);
    }
    settings.SetCell(drone, kMassCell, "2");
    EXPECT_NEAR(TotalMassKg(BomRows({drone}, settings, BomView::Structured)), 2.0, 1e-12);
    settings.SetCell(drone, kMassCell, "");
    settings.SetCell(drone.children[0], kMassCell, "");
    EXPECT_NEAR(TotalMassKg(BomRows({drone}, settings, BomView::Structured)), 0.78, 1e-12);
}

TEST(MirrorSymmetryTest, FindsPartsWithoutHands) {
    using spark3d::kernel::HasMirrorPlane;
    const auto box = KernelAdapter::MakeBox(30, 20, 10);
    ASSERT_TRUE(box);
    EXPECT_TRUE(HasMirrorPlane(box.value));
    const auto rod = KernelAdapter::MakeCylinder(4, 30);
    ASSERT_TRUE(rod);
    EXPECT_TRUE(HasMirrorPlane(rod.value));

    const auto with = [&](spark3d::kernel::Vec3 at) {
        const auto lug = KernelAdapter::MakeBox(5, 5, 5, at);
        return KernelAdapter::Boolean(box.value, lug.value, spark3d::kernel::BooleanOp::Fuse);
    };
    const auto middle = with({12.5, 0, 10});
    const auto corner = with({0, 0, 10});
    ASSERT_TRUE(middle && corner);
    EXPECT_TRUE(HasMirrorPlane(middle.value));
    EXPECT_FALSE(HasMirrorPlane(corner.value));
    EXPECT_FALSE(HasMirrorPlane({}));
}

TEST(OtherBarsTest, TheCutListFindsBarsThatNoFrameMade) {
    using spark3d::kernel::BooleanOp;
    DocumentSession session;
    const auto add = [&](FeatureType type, std::map<std::string, double> values, spark3d::kernel::Vec3 at) {
        FeatureNode f;
        f.type = type;
        f.origin = at;
        f.parameters = std::move(values);
        const auto done = session.AddFeature(f);
        EXPECT_TRUE(done.ok) << done.error;
        return done.affectedBodyIds.at(0);
    };
    const auto tube = [&](double y) {
        const auto outside = add(FeatureType::Cylinder, {{param::kRadius, 8}, {param::kHeight, 300}}, {0, y, 0});
        const auto inside = add(FeatureType::Cylinder, {{param::kRadius, 7}, {param::kHeight, 300}}, {0, y, 0});
        FeatureNode cut;
        cut.type = FeatureType::CombineBodies;
        cut.booleanOp = BooleanOp::Cut;
        cut.targetBodyId = outside;
        cut.toolBodyIds = {inside};
        const auto done = session.AddFeature(cut);
        EXPECT_TRUE(done.ok) << done.error;
    };
    tube(0);
    tube(100);
    add(FeatureType::Box, {{param::kDx, 20}, {param::kDy, 10}, {param::kDz, 120}}, {200, 0, 0});
    add(FeatureType::Box, {{param::kDx, 50}, {param::kDy, 40}, {param::kDz, 60}}, {300, 0, 0}); // A block, no bar
    const auto rows = OtherBars(session);
    ASSERT_EQ(rows.size(), 2U);
    EXPECT_EQ(rows[0].name, "Bar 20 x 10");
    EXPECT_DOUBLE_EQ(rows[0].length, 120.0);
    EXPECT_EQ(rows[1].name, "Tube Ø16 x 1");
    EXPECT_EQ(rows[1].quantity, 2);
    EXPECT_DOUBLE_EQ(rows[1].length, 300.0);
    EXPECT_DOUBLE_EQ(rows[1].endAngle, 0.0);
    EXPECT_TRUE(rows[1].fromBar);
}

} // namespace
