// The ground around a building and its property line
#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/element_shape.hpp"
#include "spark3d/bim/model_audit.hpp"
#include "spark3d/bim/part_form.hpp"
#include "spark3d/bim/schedules.hpp"
#include "spark3d/bim/site_parts.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <utility>

using namespace spark3d::bim;

namespace {

/// A floor of 10 x 8 m whose bottom is at this height, with a wall on it
IfcDocument House(double bottom) {
    auto building = EmptyBuilding("House", 1, 3.0);
    IfcElement floor{"FLOOR", "Floor", IfcElementType::Slab, IfcDiscipline::Architecture, "LVL_1", "", "Concrete", "", BimPhase::NewConstruction, {}, {}};
    SetForm(floor, AreaForm({{{0, 0, bottom}, {10, 0, bottom}, {10, 8, bottom}, {0, 8, bottom}}}, 0.2));
    building.AddElement(floor);
    IfcElement wall{"WALL", "Wall", IfcElementType::Wall, IfcDiscipline::Architecture, "LVL_1", "", "Brick", "", BimPhase::NewConstruction, {}, {}};
    SetForm(wall, RunForm({0, 0.15, bottom + 0.2}, {10, 0.15, bottom + 0.2}, 0.3, 2.5));
    building.AddElement(wall);
    UpdateShapes(building);
    return building;
}

std::vector<Vec3> Square(double z) {
    return {{-10, -10, z}, {20, -10, z}, {20, 20, z}, {-10, 20, z}};
}

const IfcElement& Part(const IfcDocument& building, const char* property) {
    return *std::find_if(building.Elements().begin(), building.Elements().end(), [&](const auto& part) { return part.properties.contains(property); });
}

/// Each edge of a closed shape belongs to two triangles that use it in opposite directions.
bool IsClosed(const ElementMesh& mesh) {
    std::map<std::pair<std::uint32_t, std::uint32_t>, int> edges;
    for (const auto& t : mesh.triangles) {
        for (std::size_t i = 0; i < 3; ++i) {
            ++edges[{t[i], t[(i + 1) % 3]}];
        }
    }
    return std::all_of(edges.begin(), edges.end(), [&](const auto& each) { return each.second == 1 && edges.contains({each.first.second, each.first.first}); });
}

} // namespace

TEST(Site, FlatGroundIsDugOutForTheFloor) {
    auto building = House(-0.5);
    ASSERT_TRUE(SetTerrain(building, {Square(-0.1), 1.0}));
    // 30 x 30 x 1 m, without the floor of 10 x 8 m that lies 0.4 m deep in it
    EXPECT_NEAR(DugOut(building), 32.0, 0.01);
    EXPECT_NEAR(SolidVolume(Part(building, kTerrain)), 900.0 - 32.0, 0.05);
    ASSERT_TRUE(MovePart(building, "FLOOR", {0, 0, -0.5}));
    UpdateShapes(building);
    EXPECT_NEAR(DugOut(building), 72.0, 0.01);
    building.RemoveElement("FLOOR");
    building.RemoveElement("WALL");
    UpdateShapes(building);
    EXPECT_NEAR(DugOut(building), 0.0, 1e-9);
}

TEST(Site, ASlopeAndAGridOfPointsMakeClosedGround) {
    auto building = EmptyBuilding("Empty", 1, 3.0);
    std::vector<Vec3> points;
    for (int x = 0; x <= 20; ++x) {
        for (int y = 0; y <= 20; ++y) {
            points.push_back({x * 1.0, y * 1.0, 0.1 * x + 5.0});
        }
    }
    ASSERT_TRUE(SetTerrain(building, {points, 1.0}));
    const auto& ground = Part(building, kTerrain);
    EXPECT_TRUE(IsClosed(ShapeOf(ground)));
    EXPECT_NEAR(SolidVolume(ground), 400.0 * (1.0 + 1.0), 0.01); // Between 1 and 3 m high
    EXPECT_NEAR(ground.bounds.max.z, 7.0, 1e-6);
}

TEST(Site, TheGroundIsKeptInIfcFiles) {
    auto building = House(-0.5);
    ASSERT_TRUE(SetTerrain(building, {{{-10, -10, 0}, {20, -10, 1.25}, {20, 20, 2}, {-10, 20, 0.5}, {4, 15, 1}}, 2.0}));
    ASSERT_TRUE(SetPropertyLine(building, {{{-8, -8, 0}, {18, -8, 0}, {18, 18, 0}, {-8, 18, 0}}, 3.0}));
    const auto text = building.SerializeIfc4();
    ASSERT_TRUE(text) << text.error;
    EXPECT_NE(text.value.find("IFCGEOGRAPHICELEMENT"), std::string::npos);
    const auto read = IfcDocument::ParseIfc4(text.value);
    ASSERT_TRUE(read) << read.error;
    EXPECT_EQ(TerrainOf(read.value), TerrainOf(building));
    EXPECT_EQ(PropertyLineOf(read.value), PropertyLineOf(building));
    EXPECT_TRUE(IsSitePart(Part(read.value, kTerrain)));
    EXPECT_NEAR(SolidVolume(Part(read.value, kTerrain)), SolidVolume(Part(building, kTerrain)), 0.01);
}

TEST(Site, PartsBeyondThePropertyLineAreFound) {
    auto building = House(0.0);
    ASSERT_TRUE(SetPropertyLine(building, {{{-5, -2, 0}, {15, -2, 0}, {15, 12, 0}, {-5, 12, 0}}, 3.0}));
    EXPECT_NEAR(AreaOf(*PropertyLineOf(building)), 280.0, 1e-9);
    auto faults = SiteFaultsOf(building);
    ASSERT_EQ(faults.size(), 1U); // The wall is 2 m away. Floors may be closer than the setback.
    EXPECT_EQ(faults.front().part, "WALL");
    EXPECT_FALSE(faults.front().isOutside);
    EXPECT_NEAR(faults.front().distance, 2.0, 1e-6);
    ASSERT_TRUE(MovePart(building, "FLOOR", {0, -3, 0}));
    faults = SiteFaultsOf(building);
    ASSERT_EQ(faults.size(), 2U);
    EXPECT_TRUE(faults.front().isOutside);
    EXPECT_NEAR(faults.front().distance, 1.0, 1e-6);
    const auto report = BimModelAudit::RunAudit(building);
    EXPECT_EQ(std::count_if(report.issues.begin(), report.issues.end(), [](const auto& each) { return each.code == "AUD-PROPERTY-LINE"; }), 2);
}

TEST(Site, ListsAndCollisionsLeaveTheGroundOut) {
    auto building = House(-0.5);
    const auto before = ScheduleOf(building, ScheduleKind::Parts).lines.size();
    ASSERT_TRUE(SetTerrain(building, {Square(0.0), 1.0}));
    ASSERT_TRUE(SetPropertyLine(building, {Square(0.0), 0.0}));
    EXPECT_EQ(ScheduleOf(building, ScheduleKind::Parts).lines.size(), before);
    EXPECT_TRUE(building.DetectClashes().empty());
    EXPECT_FALSE(MovePart(building, Part(building, kTerrain).globalId, {1, 0, 0}));
    ASSERT_TRUE(SetTerrain(building, {Square(0.5), 1.0})); // Takes the place of the first one
    EXPECT_EQ(std::count_if(building.Elements().begin(), building.Elements().end(), IsSitePart), 2);
    EXPECT_GT(Part(building, kPropertyLine).bounds.min.z, 0.49); // The line lies on the new ground.
}

TEST(Site, WrongInputIsRefused) {
    auto building = EmptyBuilding("Empty", 1, 3.0);
    EXPECT_FALSE(SetTerrain(building, {{{0, 0, 0}, {1, 0, 0}, {2, 0, 0}}, 1.0}));
    EXPECT_FALSE(SetTerrain(building, {{{0, 0, 0}, {1, 0, 0}, {5.0e6, 1, 0}}, 1.0}));
    EXPECT_FALSE(SetPropertyLine(building, {{{0, 0, 0}, {10, 10, 0}, {10, 0, 0}, {0, 10, 0}}, 0.0}));
    EXPECT_TRUE(building.Elements().empty());
}

TEST(Site, PointsAreReadFromSurveys) {
    const auto plain = PointsFrom("x,y,z\n1.5,2,3\n4 5 6\r\n-7;8;9.25\n");
    ASSERT_TRUE(plain) << plain.error;
    ASSERT_EQ(plain.value.size(), 3U);
    EXPECT_EQ(plain.value[2], (Vec3{-7, 8, 9.25}));
    const auto numbered = PointsFrom("101,10,20,1.5,TREE\n102,11,21,1.6,EDGE\n103,12,20,1.7\n");
    ASSERT_TRUE(numbered) << numbered.error;
    EXPECT_EQ(numbered.value.front(), (Vec3{10, 20, 1.5}));
    EXPECT_FALSE(PointsFrom("nothing here\n"));
}

TEST(Site, LargeSurveysAreThinnedAndKeepTheirSize) {
    std::vector<Vec3> points;
    for (int x = 0; x <= 100; ++x) {
        for (int y = 0; y <= 100; ++y) {
            points.push_back({x * 1.0, y * 1.0, 0.0});
        }
    }
    const auto few = Thinned(points);
    EXPECT_LE(few.size(), kMostTerrainPoints);
    EXPECT_GT(few.size(), kMostTerrainPoints / 2);
    auto building = House(-0.5);
    ASSERT_TRUE(SetTerrain(building, {points, 1.0}));
    EXPECT_NEAR(DugOut(building), 40.0, 0.05);
    EXPECT_GT(Part(building, kTerrain).bounds.SizeX(), 97.0);
}
