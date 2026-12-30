// Ducts, pipes, equipment and circuits
#include "spark3d/bim/authoring.hpp"
#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/circuits.hpp"
#include "spark3d/bim/element_shape.hpp"
#include "spark3d/bim/equipment.hpp"
#include "spark3d/bim/part_amounts.hpp"
#include "spark3d/bim/part_details.hpp"
#include "spark3d/bim/part_form.hpp"
#include "spark3d/bim/schedules.hpp"
#include "spark3d/bim/service_sizes.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <map>
#include <numbers>
#include <utility>

using namespace spark3d::bim;

namespace {

std::string AddRun(IfcDocument& building, IfcElementType type, const Vec3& from, const Vec3& to, double width, double height, bool isRound = false) {
    IfcElement part{NewPartId(building, type), NewPartName(building, type), type, IfcDiscipline::MEP, "LVL_1", "", type == IfcElementType::Duct ? "Galvanized steel" : "Copper", "", BimPhase::NewConstruction, {}, {}};
    auto form = RunForm(from, to, width, height);
    form.isRound = isRound;
    SetForm(part, std::move(form));
    building.AddElement(part);
    return part.globalId;
}

std::vector<IfcElement> Fittings(const IfcDocument& building) {
    std::vector<IfcElement> out;
    std::copy_if(building.Elements().begin(), building.Elements().end(), std::back_inserter(out), [](const auto& part) { return IsDetail(part); });
    return out;
}

/// Every edge of a closed shape belongs to two triangles that run through it in opposite ways.
bool IsClosed(const ElementMesh& mesh) {
    std::map<std::pair<std::uint32_t, std::uint32_t>, int> edges;
    for (const auto& t : mesh.triangles) {
        for (std::size_t i = 0; i < 3; ++i) {
            const auto a = t[i];
            const auto b = t[(i + 1) % 3];
            edges[{std::min(a, b), std::max(a, b)}] += a < b ? 1 : -1;
        }
    }
    return std::all_of(edges.begin(), edges.end(), [](const auto& each) { return each.second == 0; });
}

const EquipmentKind& Kind(const char* name) {
    const auto& all = EquipmentKinds();
    return *std::find_if(all.begin(), all.end(), [&](const auto& each) { return std::string(each.name) == name; });
}

std::string Put(IfcDocument& building, const char* kind, const Vec3& base) {
    const auto added = AddEquipment(building, Kind(kind), "LVL_1", base, 0.0);
    EXPECT_TRUE(added) << added.error;
    return added.value;
}

const Vec3& End(const IfcDocument& building, const std::string& id, std::size_t end) {
    static Vec3 at;
    at = building.FindElement(id)->form->line[end];
    return at;
}

} // namespace

TEST(Services, ABendJoinsTwoDucts) {
    for (const bool isRound : {true, false}) {
        auto building = EmptyBuilding("Duct");
        const auto a = AddRun(building, IfcElementType::Duct, {0, 0, 2.5}, {4, 0, 2.5}, 0.4, isRound ? 0.4 : 0.2, isRound);
        const auto b = AddRun(building, IfcElementType::Duct, {4, 0, 2.5}, {4, 3, 2.5}, 0.4, isRound ? 0.4 : 0.2, isRound);
        UpdateShapes(building);
        const auto fittings = Fittings(building);
        ASSERT_EQ(fittings.size(), 1U);
        const auto& bend = fittings.front();
        EXPECT_EQ(bend.ifcClass, "IFCDUCTFITTING");
        EXPECT_EQ(bend.name, "Bend 90°");
        EXPECT_NEAR(building.FindElement(a)->bounds.max.x, 3.6, 1e-6); // The bend takes as much as the duct is wide.
        EXPECT_NEAR(building.FindElement(b)->bounds.min.y, 0.4, 1e-6);
        EXPECT_NEAR(bend.bounds.min.x, 3.6, 1e-6);
        EXPECT_NEAR(bend.bounds.max.y, 0.4, 1e-6);
        const auto shape = ShapeOf(bend);
        EXPECT_TRUE(IsClosed(shape));
        const double area = isRound ? std::numbers::pi * 0.04 : 0.08;
        EXPECT_NEAR(SolidVolume(bend), area * 0.4 * std::numbers::pi / 2.0, 0.05 * area); // Pappus
        EXPECT_GT(PartAmounts(building).MassOf(bend), 1.0);
        EXPECT_LT(PartAmounts(building).MassOf(bend), 10.0);
    }
}

TEST(Services, DuctsOfDifferentSizesAndBranches) {
    auto building = EmptyBuilding("Duct");
    AddRun(building, IfcElementType::Duct, {0, 0, 2.5}, {4, 0, 2.5}, 0.4, 0.2);
    AddRun(building, IfcElementType::Duct, {4, 0, 2.5}, {8, 0, 2.5}, 0.2, 0.2, true);
    const auto branch = AddRun(building, IfcElementType::Duct, {2, 0, 2.5}, {2, 3, 2.5}, 0.125, 0.125, true);
    UpdateShapes(building);
    const auto fittings = Fittings(building);
    ASSERT_EQ(fittings.size(), 2U);
    std::vector<std::string> names;
    for (const auto& each : fittings) {
        names.push_back(each.name);
        EXPECT_TRUE(IsClosed(ShapeOf(each))) << each.name;
        EXPECT_GT(SolidVolume(each), 0.0);
    }
    std::sort(names.begin(), names.end());
    EXPECT_EQ(names, (std::vector<std::string>{"Branch", "Reducer"}));
    EXPECT_NEAR(building.FindElement(branch)->bounds.min.y, 0.25, 1e-6); // 0.2 m to the side of the main duct, and a neck of 50 mm

    // Fittings go and come with their ducts, and survive a file.
    const auto again = IfcDocument::ParseIfc4(building.SerializeIfc4().value);
    ASSERT_TRUE(again);
    EXPECT_EQ(Fittings(again.value).size(), 2U);
    EXPECT_TRUE(again.value.FindElement(branch)->form->isRound);
    building.RemoveElement(branch);
    UpdateShapes(building);
    EXPECT_EQ(Fittings(building).size(), 1U);
}

TEST(Services, ThreeAndFourEndsMakeATeeAndACross) {
    auto building = EmptyBuilding("Pipe");
    AddRun(building, IfcElementType::Pipe, {0, 0, 1}, {1, 0, 1}, 0.028, 0.028);
    AddRun(building, IfcElementType::Pipe, {1, 0, 1}, {2, 0, 1}, 0.022, 0.022);
    AddRun(building, IfcElementType::Pipe, {1, 0, 1}, {1, 0, 2}, 0.015, 0.015);
    UpdateShapes(building);
    ASSERT_EQ(Fittings(building).size(), 1U);
    EXPECT_EQ(Fittings(building).front().name, "Tee");
    AddRun(building, IfcElementType::Pipe, {1, 0, 1}, {1, 1, 1}, 0.015, 0.015);
    UpdateShapes(building);
    ASSERT_EQ(Fittings(building).size(), 1U);
    EXPECT_EQ(Fittings(building).front().name, "Cross");
}

TEST(Services, JoinedDuctsFollowAndKeepTheirDirections) {
    auto building = EmptyBuilding("Duct");
    const auto main = AddRun(building, IfcElementType::Duct, {0, 0, 2.7}, {10, 0, 2.7}, 0.2, 0.2, true);
    const auto branch = AddRun(building, IfcElementType::Duct, {5, 0, 2.7}, {5, 4, 2.7}, 0.125, 0.125, true);
    const auto drop = AddRun(building, IfcElementType::Duct, {5, 4, 2.7}, {5, 4, 2.45}, 0.125, 0.125, true);
    const auto outlet = Put(building, "Supply Diffuser", {5, 4, 2.4});
    UpdateShapes(building);

    ASSERT_TRUE(MoveJoined(building, {main}, {0, -1, 0.1}));
    EXPECT_NEAR(End(building, branch, 0).y, -1.0, 1e-9); // Longer
    EXPECT_NEAR(End(building, branch, 0).z, 2.8, 1e-9);  // and higher
    EXPECT_NEAR(End(building, branch, 1).z, 2.8, 1e-9);
    EXPECT_NEAR(End(building, drop, 1).z, 2.45, 1e-9); // The outlet stays where it is.
    EXPECT_NEAR(building.FindElement(outlet)->bounds.Center().y, 4.0, 1e-9);

    ASSERT_TRUE(MoveJoined(building, {outlet}, {2, 1, 0}));
    EXPECT_NEAR(End(building, drop, 0).x, 7.0, 1e-9);
    EXPECT_NEAR(End(building, branch, 1).y, 5.0, 1e-9);
    EXPECT_NEAR(End(building, branch, 0).x, 7.0, 1e-9); // It slides along the main duct,
    EXPECT_NEAR(End(building, main, 0).x, 0.0, 1e-9);   // which stays.
    EXPECT_NEAR(End(building, main, 1).x, 10.0, 1e-9);

    const auto before = building.SerializeIfc4().value;
    EXPECT_FALSE(MoveJoined(building, {main}, {0, 8, 0})); // Beyond the outlet
    EXPECT_EQ(building.SerializeIfc4().value, before);
}

TEST(Services, FrictionAgreesWithMoodysDiagram) {
    EXPECT_NEAR(FrictionFactor(1.0e5, 0.0), 0.0180, 2e-4);
    EXPECT_NEAR(FrictionFactor(1.0e5, 0.001), 0.0222, 2e-4);
    EXPECT_NEAR(FrictionFactor(1000.0, 0.01), 0.064, 1e-9);
    EXPECT_NEAR(PeakWaterFlow(1.0, 0.15), 0.54, 1e-9);
    EXPECT_NEAR(PeakWaterFlow(0.15, 0.15), 0.15, 1e-9);
}

TEST(Services, DuctsGetTheirSizesFromTheOutletsBehindThem) {
    auto building = EmptyBuilding("Air");
    Put(building, "Air Handling Unit", {0, 0, 2.2});
    const auto main = AddRun(building, IfcElementType::Duct, {0.6, 0, 2.7}, {12, 0, 2.7}, 0.5, 0.5, true);
    std::vector<std::string> outlets;
    for (const double x : {4.0, 8.0, 11.9}) {
        outlets.push_back(Put(building, "Supply Diffuser", {x, 3, 2.4}));
        auto device = *building.FindElement(outlets.back());
        device.properties[kFlow] = "50";
        building.UpdateElement(device);
        const auto runs = ConnectToRun(building, outlets.back());
        ASSERT_TRUE(runs) << runs.error;
        EXPECT_EQ(runs.value.size(), 2U);
    }
    const auto plan = PlanSizes(building, {});
    ASSERT_TRUE(plan) << plan.error;
    EXPECT_EQ(plan.value.runs.size(), 7U);
    const auto& first = *std::find_if(plan.value.runs.begin(), plan.value.runs.end(), [&](const auto& each) { return each.id == main; });
    EXPECT_NEAR(first.flow, 150.0, 1e-9);
    EXPECT_NEAR(first.width, 0.25, 1e-9); // 3.06 m/s. With 200 mm it would be 4.8 m/s.
    EXPECT_NEAR(first.speed, 0.15 / (std::numbers::pi * 0.25 * 0.0625), 1e-6);
    // A common friction chart gives about 0.45 Pa/m for 150 l/s in 250 mm.
    EXPECT_NEAR(first.friction, 0.45, 0.05);
    ASSERT_EQ(plan.value.networks.size(), 1U);
    EXPECT_NEAR(plan.value.networks[0].flow, 150.0, 1e-9);
    EXPECT_GT(plan.value.networks[0].loss, 11.0 * first.friction * 0.3);
    EXPECT_EQ(plan.value.networks[0].farthest, building.FindElement(outlets.back())->name);
    GiveSizes(building, plan.value);
    EXPECT_NEAR(building.FindElement(main)->form->width, 0.25, 1e-9);
    EXPECT_NEAR(building.FindElement(main)->bounds.SizeY(), 0.25, 0.01);

    AddRun(building, IfcElementType::Duct, {4, 3, 2.7}, {8, 3, 2.7}, 0.2, 0.2, true);
    EXPECT_FALSE(PlanSizes(building, {})); // A ring
    EXPECT_FALSE(PlanSizes(EmptyBuilding("Nothing"), {}));
}

TEST(Services, PipesForWaterAndHeating) {
    auto building = EmptyBuilding("Water");
    Put(building, "Water Meter", {0, 0, 1.0});
    const auto main = AddRun(building, IfcElementType::Pipe, {0, 0, 1.05}, {6, 0, 1.05}, 0.05, 0.05);
    for (const auto& [kind, x] : {std::pair{"Washbasin", 1.0}, std::pair{"Shower", 3.0}, std::pair{"Toilet", 5.0}}) {
        ASSERT_TRUE(ConnectToRun(building, Put(building, kind, {x, 2, 0.0})));
    }
    Put(building, "Boiler", {0, 10, 0});
    const auto warm = AddRun(building, IfcElementType::Pipe, {0, 10, 0.3}, {6, 10, 0.3}, 0.05, 0.05);
    for (const double x : {2.0, 4.0, 5.9}) {
        ASSERT_TRUE(ConnectToRun(building, Put(building, "Radiator", {x, 11, 0.12})));
    }
    const auto plan = PlanSizes(building, {});
    ASSERT_TRUE(plan) << plan.error;
    std::map<std::string, RunSize> runs;
    for (const auto& each : plan.value.runs) {
        runs[each.id] = each;
    }
    EXPECT_NEAR(runs[main].flow, 1.48 * std::pow(0.35, 0.19) - 0.94, 1e-9);
    EXPECT_NEAR(runs[main].width, 0.018, 1e-9); // 15 mm would be 2.2 m/s
    EXPECT_NEAR(runs[warm].flow, 3000.0 / 41800.0, 1e-9);
    EXPECT_NEAR(runs[warm].width, 0.022, 1e-9); // In 18 mm it would rub with more than 100 Pa/m.
    EXPECT_LE(runs[warm].friction, 100.0);
    EXPECT_EQ(plan.value.networks.size(), 2U);
}

TEST(Services, CircuitsHaveBreakersAndCables) {
    auto building = EmptyBuilding("Power");
    EXPECT_FALSE(MakeCircuits(building, {}));
    Put(building, "Distribution Board", {0, 0, 1.3});
    for (int i = 0; i < 10; ++i) {
        Put(building, "Socket", {1.0 + i, 0, 0.26});
        Put(building, "Ceiling Light", {1.0 + i, 2, 2.4});
    }
    Put(building, "Cooker", {5, 4, 0});
    ASSERT_TRUE(MakeCircuits(building, {}));
    auto circuits = CircuitsOf(building);
    ASSERT_EQ(circuits.size(), 4U); // The cooker, the lights, and two for ten sockets
    const auto& cooker = circuits[0];
    EXPECT_EQ(cooker.phases, 3);
    EXPECT_NEAR(cooker.current, 7000.0 / (400.0 * std::sqrt(3.0)), 1e-9);
    EXPECT_EQ(cooker.breaker, 16.0);
    EXPECT_EQ(cooker.cable, "2.5 mm²");
    EXPECT_EQ(circuits[1].devices.size(), 10U);
    EXPECT_EQ(circuits[1].breaker, 10.0);
    EXPECT_EQ(circuits[2].devices.size(), 8U);
    EXPECT_NEAR(circuits[2].current, 1600.0 / 230.0, 1e-9);
    // 2 x 0.0225 ohm mm2/m x length x current / 2.5 mm2
    EXPECT_NEAR(circuits[2].drop, 100.0 * 2.0 * 0.0225 * circuits[2].length * circuits[2].current / 2.5 / 230.0, 1e-9);
    EXPECT_TRUE(std::all_of(circuits.begin(), circuits.end(), [](const auto& each) { return each.IsRight(); }));

    ASSERT_TRUE(MakeCircuits(building, {true, 12, 8})); // Again, for the USA
    const auto read = IfcDocument::ParseIfc4(building.SerializeIfc4().value);
    ASSERT_TRUE(read);
    circuits = CircuitsOf(read.value);
    ASSERT_EQ(circuits.size(), 4U);
    EXPECT_EQ(circuits[0].voltage, 240.0);
    EXPECT_EQ(circuits[0].breaker, 30.0);
    EXPECT_EQ(circuits[0].cable, "AWG 10");
    EXPECT_EQ(circuits[2].cable, "AWG 12");
    EXPECT_EQ(ScheduleOf(read.value, ScheduleKind::Circuits).lines.size(), 4U);
    EXPECT_EQ(ScheduleOf(read.value, ScheduleKind::Equipment).lines.size(), 22U);
}

TEST(Services, RunsAreListedBySize) {
    auto building = EmptyBuilding("Duct");
    AddRun(building, IfcElementType::Duct, {0, 0, 2.5}, {4, 0, 2.5}, 0.2, 0.2, true);
    AddRun(building, IfcElementType::Duct, {4, 0, 2.5}, {4, 3, 2.5}, 0.2, 0.2, true);
    UpdateShapes(building);
    const auto list = ScheduleOf(building, ScheduleKind::Runs);
    ASSERT_EQ(list.lines.size(), 2U);
    EXPECT_EQ(list.lines[0].cells[1].text, "Ø 200");
    EXPECT_NEAR(*list.lines[0].cells[4].number, 7.0, 1e-9);
    EXPECT_EQ(list.lines[1].cells[1].text, "Bend 90°");
}
