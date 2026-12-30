// What AI assistants ask of a building
#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/building_requests.hpp"
#include "spark3d/bim/scene_model.hpp"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

namespace {

using namespace spark3d::bim;
using nlohmann::json;

TEST(BuildingRequests, AHouseIsBuiltInOneGo) {
    auto building = EmptyBuilding("House", 2);
    const auto made = ChangeBuilding(building, R"([
        {"do": "level", "name": "Attic"},
        {"do": "wall", "name": "South", "from": [0, 0], "to": [8000, 0], "thickness": 300},
        {"do": "door", "wall": "South", "offset": 3000},
        {"do": "window", "wall": "South", "offset": 6000},
        {"do": "floor", "from": [8000, 5000], "to": [0, 0], "material": "Wood"},
        {"do": "roof", "level": "Attic", "from": [0, 0], "to": [8000, 5000]},
        {"do": "room", "name": "Kitchen", "from": [300, 300], "to": [4000, 4000]},
        {"do": "column", "at": [4000, 2500]},
        {"do": "footing", "at": [4000, 2500]},
        {"do": "beam", "from": [0, 2500], "to": [8000, 2500]},
        {"do": "stair", "at": [1000, 1000]},
        {"do": "duct", "from": [0, 1000, 2500], "to": [6000, 1000, 2500]},
        {"do": "pipe", "from": [0, 4000, 200], "to": [6000, 4000, 200]},
        {"do": "copy", "part": "South", "by": [0, 5000]},
        {"do": "set", "part": "Kitchen", "name": "Bath"}
    ])");
    ASSERT_TRUE(made) << made.error;
    EXPECT_EQ(json::parse(made.value).size(), 15U);
    EXPECT_EQ(building.Levels().size(), 3U);
    EXPECT_NEAR(building.Levels().back().elevationMeters, 6.0, 1e-9);
    const auto seen = json::parse(DescribeBuilding(building));
    EXPECT_EQ(seen["parts"].size(), 15U) << "the wall was copied with its door and window";
    const auto baths = json::parse(DescribeBuilding(building, "bath"));
    ASSERT_EQ(baths["parts"].size(), 1U);
    EXPECT_EQ(baths["parts"][0]["max"][0], 4000.0) << "in mm";
}

TEST(BuildingRequests, AFailedStepChangesNothing) {
    auto building = EmptyBuilding("House");
    const auto refused = [&](const char* steps) {
        const auto made = ChangeBuilding(building, steps);
        EXPECT_FALSE(made) << steps;
        EXPECT_TRUE(building.Elements().empty()) << steps;
        return made.error;
    };
    EXPECT_NE(refused(R"([{"do": "wall", "from": [0, 0], "to": [5000, 0]}, {"do": "door", "wall": "North"}])").find("Step 2 (door): There is no wall \"North\""), std::string::npos);
    EXPECT_NE(refused(R"([{"do": "wall", "from": [0, 0]}])").find("\"to\""), std::string::npos);
    EXPECT_NE(refused(R"([{"do": "wall", "from": [0, "a"], "to": [1, 2]}])").find("wrong type"), std::string::npos);
    EXPECT_NE(refused(R"([{"do": "column", "at": [0, 0]}])").find("level above"), std::string::npos);
    EXPECT_NE(refused(R"([{"do": "castle"}])").find("no kind of step"), std::string::npos);
    EXPECT_NE(refused(R"([7])").find("Step 1"), std::string::npos);
    EXPECT_NE(refused("{").find("list"), std::string::npos);
}

TEST(BuildingRequests, EveryCheckAnswers) {
    const auto building = BimViewerSession::BuildDemoOfficeBuilding();
    for (const auto& name : BuildingChecks()) {
        const auto checked = CheckBuilding(building, name);
        ASSERT_TRUE(checked) << name;
        EXPECT_GT(checked.value.size(), 2U) << name;
    }
    EXPECT_FALSE(CheckBuilding(building, "bim_export_ifc")) << "no check writes a file";
}

/// The IDs of new parts end with random signs.
const IfcElement& PartNamed(const IfcDocument& building, const char* name) {
    const auto& parts = building.Elements();
    const auto found = std::find_if(parts.begin(), parts.end(), [name](const auto& each) { return each.name == name; });
    static const IfcElement none;
    EXPECT_NE(found, parts.end()) << name;
    return found == parts.end() ? none : *found;
}

TEST(BuildingRequests, RoofsStairsAndRailings) {
    auto building = EmptyBuilding("House", 2);
    const auto done = ChangeBuilding(building, R"([
        {"do": "wall", "from": [0, 0], "to": [8000, 0]}, {"do": "wall", "from": [8000, 0], "to": [8000, 6000]},
        {"do": "wall", "from": [8000, 6000], "to": [0, 6000]}, {"do": "wall", "from": [0, 6000], "to": [0, 0]},
        {"do": "roof", "name": "Main roof", "slope": 45, "shape": "gable", "overhang": 0},
        {"do": "stair", "name": "Main stair", "start": [1000, 1000], "plan": "half", "turn": "right", "width": 1000, "railings": true},
        {"do": "ramp", "points": [[0, -2000], [6000, -2000], [6000, -5000]], "rise": 500},
        {"do": "railing", "from": [0, -1000], "to": [3000, -1000], "height": 1100},
        {"do": "ceiling", "from": [0, 0], "to": [8000, 6000], "height": 2400},
        {"do": "glass_wall", "from": [0, 9000], "to": [5000, 9000], "height": 2500}])");
    ASSERT_TRUE(done) << done.error;
    const auto count = [&](IfcElementType type) { return std::count_if(building.Elements().begin(), building.Elements().end(), [&](const auto& part) { return part.type == type; }); };
    EXPECT_EQ(count(IfcElementType::Railing), 3);
    EXPECT_EQ(count(IfcElementType::Ramp) + count(IfcElementType::Ceiling) + count(IfcElementType::CurtainWall), 3);
    EXPECT_NEAR(PartNamed(building, "Wall 2").bounds.max.z, 3.0 + 3.1, 0.02) << "up to the gable";
    EXPECT_NE(DescribeBuilding(building, "Main stair").find("\"points\""), std::string::npos);

    ASSERT_TRUE(ChangeBuilding(building, R"([{"do": "set", "part": "Main roof", "shape": "hip", "slope": 30}])"));
    EXPECT_LT(PartNamed(building, "Wall 2").bounds.max.z, 3.5);
    ASSERT_TRUE(ChangeBuilding(building, R"([{"do": "set", "part": "Main roof", "outline": [[0, 0], [8000, 0], [8000, 9000], [4000, 9000], [4000, 6000], [0, 6000]]}])"));
    EXPECT_EQ(PartNamed(building, "Main roof").form->slopes.size(), 6U);
    const auto wrong = [&](const char* steps) { return ChangeBuilding(building, steps).error; };
    EXPECT_NE(wrong(R"([{"do": "roof", "shape": "round"}])").find("gable, hip, shed"), std::string::npos);
    EXPECT_NE(wrong(R"([{"do": "roof", "slope": 95}])").find("89"), std::string::npos);
    EXPECT_NE(wrong(R"([{"do": "set", "part": "Main stair", "to": [0, 0]}])").find("corners"), std::string::npos);
}

} // namespace
