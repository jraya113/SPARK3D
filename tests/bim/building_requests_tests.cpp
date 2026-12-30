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

} // namespace
