// Plans, sections and elevations of a building
#include "sample_house.hpp"
#include "spark3d/bim/building_view.hpp"
#include "spark3d/bim/scene_model.hpp"
#include "spark3d/bim/part_marks.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>
#include <map>
#include <numbers>

using namespace spark3d::bim;

namespace {

using Kind = ViewOfBuilding::Kind;
using Style = ViewLine::Style;

ViewOfBuilding Plan(const std::string& level = "LVL_1") {
    ViewOfBuilding view;
    view.level = level;
    return view;
}

ViewOfBuilding Upright(Kind kind, double direction, const Vec3& at = {}) {
    ViewOfBuilding view;
    view.kind = kind;
    view.direction = direction;
    view.at = at;
    return view;
}

double LengthOf(const BuildingPicture& picture, Style style, const std::string& part = {}) {
    double sum = 0.0;
    for (const auto& line : picture.lines) {
        if (line.style == style && (part.empty() || line.part == part)) {
            sum += std::hypot(line.to.x - line.from.x, line.to.y - line.from.y);
        }
    }
    return sum;
}

/// True when lines of this style cover the way between the two points
bool HasLine(const BuildingPicture& picture, Style style, const Point2& from, const Point2& to) {
    const double length = std::hypot(to.x - from.x, to.y - from.y);
    constexpr int kPlaces = 21;
    int found = 0;
    for (int i = 0; i < kPlaces; ++i) {
        const double t = (i + 0.5) / kPlaces;
        const Point2 p{from.x + (to.x - from.x) * t, from.y + (to.y - from.y) * t};
        found += std::any_of(picture.lines.begin(), picture.lines.end(), [&](const ViewLine& line) {
            const double wayX = line.to.x - line.from.x;
            const double wayY = line.to.y - line.from.y;
            const double size = std::hypot(wayX, wayY);
            const double along = ((p.x - line.from.x) * wayX + (p.y - line.from.y) * wayY) / size;
            const double beside = std::abs((p.x - line.from.x) * wayY - (p.y - line.from.y) * wayX) / size;
            return line.style == style && beside < 2e-3 && along > -2e-3 && along < size + 2e-3;
        });
    }
    return length > 0.0 && found == kPlaces;
}

const ViewHold* HoldOf(const BuildingPicture& picture, const std::string& part, const std::string& name) {
    const auto found = std::find_if(picture.holds.begin(), picture.holds.end(), [&](const ViewHold& each) { return each.part == part && each.name == name; });
    return found == picture.holds.end() ? nullptr : &*found;
}

const ViewText* TextWith(const BuildingPicture& picture, const std::string& line) {
    const auto found = std::find_if(picture.texts.begin(), picture.texts.end(), [&](const ViewText& each) { return std::find(each.lines.begin(), each.lines.end(), line) != each.lines.end(); });
    return found == picture.texts.end() ? nullptr : &*found;
}

double AreaOf(const ViewArea& area) {
    double sum = 0.0;
    for (const auto& loop : area.loops) {
        for (std::size_t i = 0; i < loop.size(); ++i) {
            const auto& a = loop[i];
            const auto& b = loop[(i + 1) % loop.size()];
            sum += (a.x * b.y - b.x * a.y) * 0.5;
        }
    }
    return std::abs(sum);
}

} // namespace

TEST(BuildingViews, APlanShowsWhatIsCutAtItsTrueSize) {
    const auto house = SampleHouse();
    const auto picture = PictureOf(house, Plan());
    ASSERT_TRUE(picture.error.empty()) << picture.error;
    // The outer faces, without the door and the window in the wall at the bottom
    EXPECT_TRUE(HasLine(picture, Style::Cut, {-0.15, -0.15}, {1.0, -0.15}));
    EXPECT_FALSE(HasLine(picture, Style::Cut, {1.0, -0.15}, {1.9, -0.15}));
    EXPECT_TRUE(HasLine(picture, Style::Cut, {1.9, -0.15}, {6.0, -0.15}));
    EXPECT_TRUE(HasLine(picture, Style::Cut, {10.15, -0.15}, {10.15, 6.15}));
    // The same material goes around the corner without a line.
    EXPECT_FALSE(HasLine(picture, Style::Cut, {-0.15, -0.15}, {0.15, 0.15}));
    EXPECT_NEAR(LengthOf(picture, Style::Cut, "WALL_12"), 6.3 + 5.7, 1e-6);
    // The layers of a wall, from its left side, which is inside
    EXPECT_TRUE(HasLine(picture, Style::Fine, {2.5, 0.13}, {3.5, 0.13}));
    EXPECT_TRUE(HasLine(picture, Style::Fine, {2.5, -0.02}, {3.5, -0.02}));
    std::map<std::string, double> areas;
    for (const auto& area : picture.areas) {
        areas[area.material] += AreaOf(area);
    }
    // Around the middle line of 32 m, with 0.9, 2 and 1 m of openings
    EXPECT_NEAR(areas["Gypsum Plaster"], 0.02 * (32.0 - 8.0 * 0.14 - 3.9), 1e-6);
    EXPECT_NEAR(areas["Brick, Fired Clay"], 0.15 * (32.0 - 8.0 * 0.055 - 3.9), 1e-6);
    EXPECT_NEAR(areas["Gypsum"], 0.1 * (5.7 - 0.8), 1e-6);
}

TEST(BuildingViews, DoorsSwingAndRoomsHaveTheirArea) {
    auto house = SampleHouse();
    auto picture = PictureOf(house, Plan());
    const auto swing = std::find_if(picture.arcs.begin(), picture.arcs.end(), [](const ViewArc& arc) { return arc.part == "DOOR_1"; });
    ASSERT_NE(swing, picture.arcs.end());
    EXPECT_NEAR(swing->center.x, 1.0, 1e-9);
    EXPECT_NEAR(swing->radius, 0.9, 1e-9);
    EXPECT_NEAR(swing->start, 0.0, 1e-9); // Closed along x, open along y
    EXPECT_NEAR(swing->sweep, std::numbers::pi / 2.0, 1e-9);
    const auto* kitchen = TextWith(picture, "Kitchen");
    ASSERT_TRUE(kitchen);
    EXPECT_EQ(kitchen->lines.back(), "21.66 m\xC2\xB2"); // 3.8 x 5.7
    EXPECT_NEAR(kitchen->at.x, 2.05, 1e-6);
    ASSERT_TRUE(TextWith(picture, "D101"));
    ASSERT_TRUE(TextWith(picture, "W102"));
    ASSERT_TRUE(TextWith(picture, "UP"));

    auto door = *house.FindElement("DOOR_1");
    door.properties[kHinge] = "end";
    door.properties[kOpens] = "right";
    door.properties[kMark] = "D7";
    ASSERT_TRUE(house.UpdateElement(door));
    picture = PictureOf(house, Plan());
    EXPECT_NEAR(picture.arcs.front().center.x, 1.9, 1e-9);
    EXPECT_NEAR(picture.arcs.front().start, std::numbers::pi, 1e-6);
    EXPECT_TRUE(TextWith(picture, "D7"));
    EXPECT_EQ(MarksOf(house).at("DOOR_2"), "D101");
    auto view = Plan();
    view.imperial = true;
    EXPECT_TRUE(TextWith(PictureOf(house, view), "233 sq ft"));
}

/// The doors of the examples are plain boxes.
TEST(BuildingViews, DoorsThatAreBoxesSwingToo) {
    const auto house = BimViewerSession::BuildGableHouseTemplate();
    ASSERT_FALSE(house.FindElement("DOOR_H")->form);
    const auto picture = PictureOf(house, Plan());
    ASSERT_EQ(picture.arcs.size(), 1U);
    EXPECT_EQ(picture.arcs.front().part, "DOOR_H");
    EXPECT_NEAR(picture.arcs.front().radius, 0.9, 1e-9);
}

TEST(BuildingViews, LevelNamesDoNotOverlapAtASmallScale) {
    auto view = Upright(Kind::Section, 180.0, {2.0, 0.0, 0.0});
    const auto heights = [&](double scale) {
        view.scale = scale;
        std::vector<double> out;
        for (const auto& text : PictureOf(SampleHouse(), view).texts) {
            if (text.part == kLevelPart) {
                out.push_back(text.at.y);
                EXPECT_EQ(text.lines.size(), scale < 200.0 ? 2U : 1U);
            }
        }
        std::sort(out.begin(), out.end());
        return out;
    };
    EXPECT_GE(heights(100.0).size(), 2U);
    const auto small = heights(500.0);
    EXPECT_GE(small.size(), 2U);
    for (std::size_t i = 1; i < small.size(); ++i) {
        EXPECT_GE((small[i] - small[i - 1]) * 1000.0 / 500.0, 4.0) << "mm on the paper";
    }
}

TEST(BuildingViews, LongLevelNamesBeginBehindTheTriangle) {
    auto house = SampleHouse();
    house.AddLevel({"LONG", "Level 3 (Roof and Terrace)", 9.0});
    auto view = Upright(Kind::Section, 180.0, {2.0, 0.0, 0.0});
    view.scale = 500.0;
    const auto picture = PictureOf(house, view);
    double wide = 0.0;
    double middle = 0.0;
    for (const auto& text : picture.texts) {
        if (text.part == kLevelPart) {
            wide = std::max(wide, 1.5 * static_cast<double>(text.lines.front().size()));
            middle = text.at.x;
        }
    }
    EXPECT_GT(wide, 40.0);
    EXPECT_GT((middle - picture.high.x) * 1000.0 / 500.0 - wide * 0.5, 10.0) << "mm on the paper";
}

TEST(BuildingViews, HoldsFollowAMovedWall) {
    auto house = SampleHouse();
    const auto before = PictureOf(house, Plan());
    const auto* left = HoldOf(before, "WALL_IN", "left");
    ASSERT_TRUE(left);
    EXPECT_NEAR(left->from.x, 3.95, 1e-9);
    ASSERT_TRUE(MovePart(house, "WALL_IN", {1.0, 0.0, 0.0}));
    UpdateShapes(house);
    const auto after = PictureOf(house, Plan());
    EXPECT_NEAR(HoldOf(after, "WALL_IN", "left")->from.x, 4.95, 1e-9);
    ASSERT_TRUE(HoldOf(after, kGridPart, "B"));
    EXPECT_NEAR(HoldOf(after, "DOOR_1", "center")->from.x, 1.45, 1e-9);
}

TEST(BuildingViews, ASectionHidesWhatIsBehindTheCut) {
    const auto house = SampleHouse();
    // Along y at x = 2, seen from the right: y goes to the right of the sheet when one looks against x.
    const auto picture = PictureOf(house, Upright(Kind::Section, 180.0, {2.0, 0.0, 0.0}));
    ASSERT_TRUE(picture.error.empty());
    EXPECT_TRUE(HasLine(picture, Style::Cut, {-0.15, 0.0}, {-0.15, 2.8})); // The outer face of the lower wall
    EXPECT_TRUE(HasLine(picture, Style::Cut, {0.15, 0.0}, {5.85, 0.0}));   // The floor
    EXPECT_TRUE(HasLine(picture, Style::Fine, {-0.02, 0.1}, {-0.02, 2.7})); // A layer
    // The ridge is above the middle: 3 + 2.8 at the outer faces, up by the slope.
    const double ridge = 5.8 + 3.15 * std::tan(35.0 * std::numbers::pi / 180.0);
    EXPECT_NEAR(picture.high.y, ridge + 0.25 / std::cos(35.0 * std::numbers::pi / 180.0), 1e-6);
    // The partition at x = 4 is behind the viewer, and so is the stair.
    EXPECT_EQ(LengthOf(picture, Style::Seen, "WALL_IN"), 0.0);
    EXPECT_EQ(LengthOf(picture, Style::Seen, "STAIR_1"), 0.0);
    ASSERT_TRUE(TextWith(picture, "+3.000"));
    ASSERT_TRUE(HoldOf(picture, kLevelPart, "LVL_2"));

    // Seen the other way, the partition hides the stair but for its door.
    auto other = PictureOf(house, Upright(Kind::Section, 0.0, {2.0, 0.0, 0.0}));
    EXPECT_GT(LengthOf(other, Style::Seen, "WALL_IN"), 2.0);
    EXPECT_LT(LengthOf(other, Style::Seen, "STAIR_1"), 1.01); // Only the edge of its last step, on the floor
    auto near = Upright(Kind::Section, 0.0, {2.0, 0.0, 0.0});
    near.depth = 1.0;
    EXPECT_EQ(LengthOf(PictureOf(house, near), Style::Seen, "WALL_IN"), 0.0);
}

TEST(BuildingViews, AnElevationShowsOnlyTheFront) {
    const auto house = SampleHouse();
    const auto south = PictureOf(house, Upright(Kind::Elevation, 90.0));
    ASSERT_TRUE(south.error.empty());
    EXPECT_NEAR(south.low.x, -0.65, 1e-6); // With the roof, which stands out by 0.5 m
    EXPECT_NEAR(south.high.x, 10.65, 1e-6);
    EXPECT_GT(LengthOf(south, Style::Seen, "WINDOW_1"), 6.0);
    EXPECT_EQ(LengthOf(south, Style::Seen, "WINDOW_2"), 0.0); // At the back
    EXPECT_EQ(LengthOf(south, Style::Seen, "WALL_IN"), 0.0);
    EXPECT_TRUE(south.areas.empty());
    EXPECT_TRUE(TextWith(south, "D101"));
    EXPECT_FALSE(TextWith(south, "W102"));
    const auto north = PictureOf(house, Upright(Kind::Elevation, 270.0));
    EXPECT_NEAR(north.low.x, -10.65, 1e-6); // x goes to the left.
    EXPECT_TRUE(TextWith(north, "W102"));
}

TEST(BuildingViews, SaysWhyThereIsNothingToSee) {
    auto house = SampleHouse();
    EXPECT_FALSE(PictureOf(house, Plan("LVL_9")).error.empty());
    EXPECT_FALSE(PictureOf(EmptyBuilding("Empty"), Plan()).error.empty());
    EXPECT_FALSE(PictureOf(EmptyBuilding("Empty"), Upright(Kind::Elevation, 90.0)).error.empty());
    EXPECT_FALSE(PictureOf(house, Upright(Kind::Section, 0.0, {50.0, 0.0, 0.0})).error.empty());
}

TEST(BuildingViews, ALargeBuildingIsQuick) {
#ifdef SPARK3D_MEMORY_CHECKS
    constexpr double kLongest = 200.0; // The checks make everything several times slower.
#else
    constexpr double kLongest = 20.0;
#endif
    auto building = EmptyBuilding("Large", 10);
    for (int i = 0; i < 20000; ++i) {
        const std::string name = std::to_string(i + 1);
        const double x = i % 50 * 5.0;
        const double y = i / 50 % 40 * 5.0;
        IfcElement wall;
        wall.globalId = "WALL_" + name;
        wall.type = IfcElementType::Wall;
        wall.levelGlobalId = "LVL_" + std::to_string(i / 2000 + 1);
        const double z = i / 2000 * 3.0;
        wall.bounds = {{x, y, z}, {x + 4.0, y + 0.2, z + 3.0}};
        building.AddElement(wall);
    }
    for (const auto& view : {Plan("LVL_5"), Upright(Kind::Elevation, 60.0)}) {
        const auto start = std::chrono::steady_clock::now();
        const auto picture = PictureOf(building, view);
        const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        EXPECT_TRUE(picture.error.empty());
        std::cout << "[ TIME ] view of 20,000 parts in " << seconds << " s\n";
        EXPECT_LT(seconds, kLongest);
    }
}
