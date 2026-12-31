// Sloped roofs, walls under them, stairs with landings, ramps, railings, ceilings and glass walls
#include "spark3d/bim/authoring.hpp"
#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/building_text.hpp"
#include "spark3d/bim/code_compliance.hpp"
#include "spark3d/bim/element_shape.hpp"
#include "spark3d/bim/part_amounts.hpp"
#include "spark3d/bim/part_form.hpp"
#include "spark3d/bim/roofs.hpp"
#include "spark3d/bim/rooms.hpp"
#include "spark3d/bim/scene_model.hpp"
#include "spark3d/bim/stairs.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <map>
#include <string>
#include <tuple>

using namespace spark3d::bim;

namespace {

using Edge = std::vector<Vec3>;

const Edge kRectangle{{0, 0, 0}, {10, 0, 0}, {10, 6, 0}, {0, 6, 0}};
const Edge kEll{{0, 0, 0}, {12, 0, 0}, {12, 5, 0}, {6, 5, 0}, {6, 10, 0}, {0, 10, 0}};

/// True when each side of a triangle is also one of a neighbor, the other way around
bool IsClosed(const ElementMesh& mesh) {
    using Key = std::tuple<long, long, long>;
    const auto key = [&](std::uint32_t i) {
        const auto& p = mesh.points[i];
        return Key{std::lround(p.x * 1e4), std::lround(p.y * 1e4), std::lround(p.z * 1e4)};
    };
    std::map<std::pair<Key, Key>, int> sides;
    for (const auto& t : mesh.triangles) {
        for (std::size_t i = 0; i < 3; ++i) {
            const auto a = key(t[i]);
            const auto b = key(t[(i + 1) % 3]);
            if (a != b) {
                ++sides[{a, b}];
            }
        }
    }
    for (const auto& [side, count] : sides) {
        const auto back = sides.find({side.second, side.first});
        if (back == sides.end() || back->second != count) {
            return false;
        }
    }
    return !mesh.triangles.empty();
}

IfcDocument TwoLevels() {
    return EmptyBuilding("House", 2, 3.0);
}

IfcElement Roof(IfcDocument& building, const Edge& outline, const std::vector<double>& slopes, double overhang = 0.0, double thickness = 0.2) {
    const auto made = AddSlopedRoof(building, "ROOF_1", "Roof", "LVL_2", {outline, slopes, overhang, thickness, 0.0}, "Wood");
    EXPECT_TRUE(made) << made.error;
    return made ? *building.FindElement("ROOF_1") : IfcElement{};
}

void AddWalls(IfcDocument& building, const Edge& corners) {
    for (std::size_t i = 0; i < corners.size(); ++i) {
        const std::string name = std::to_string(i + 1);
        ASSERT_TRUE(BimAuthoring::AddWallBetween(building, "WALL_" + name, "Wall " + name, "LVL_1", corners[i], corners[(i + 1) % corners.size()], 0.2, 3.0, "Masonry"));
    }
    UpdateShapes(building);
}

} // namespace

TEST(SlopedRoofs, AHipRoofHasItsRidgeInTheMiddle) {
    auto building = TwoLevels();
    const auto roof = Roof(building, kRectangle, SlopesFor(kRectangle, RoofKind::Hip, 45.0));
    const auto mesh = ShapeOf(roof);
    EXPECT_TRUE(IsClosed(mesh));
    EXPECT_NEAR(SolidVolume(roof), 60.0 * std::sqrt(2.0) * 0.2, 1e-6);
    EXPECT_NEAR(roof.bounds.min.z, 3.0, 1e-9);
    EXPECT_NEAR(roof.bounds.max.z, 3.0 + 3.0 + 0.2 * std::sqrt(2.0), 1e-6); // Half the width up, and the thickness
    double left = 100.0;
    double right = 0.0;
    for (const auto& p : mesh.points) {
        if (p.z > roof.bounds.max.z - 1e-6) {
            EXPECT_NEAR(p.y, 3.0, 1e-6);
            left = std::min(left, p.x);
            right = std::max(right, p.x);
        }
    }
    EXPECT_NEAR(left, 3.0, 1e-6);
    EXPECT_NEAR(right, 7.0, 1e-6);
}

TEST(SlopedRoofs, GablesAndShedsHaveUprightEnds) {
    auto building = TwoLevels();
    EXPECT_EQ(SlopesFor(kRectangle, RoofKind::Gable, 30.0), (std::vector<double>{30, 90, 30, 90}));
    const auto gable = Roof(building, kRectangle, SlopesFor(kRectangle, RoofKind::Gable, 45.0));
    EXPECT_TRUE(IsClosed(ShapeOf(gable)));
    EXPECT_NEAR(gable.bounds.max.z, 6.0 + 0.2 * std::sqrt(2.0), 1e-6);
    ASSERT_TRUE(building.RemoveElement("ROOF_1"));
    const auto shed = Roof(building, kRectangle, SlopesFor(kRectangle, RoofKind::Shed, 45.0));
    EXPECT_TRUE(IsClosed(ShapeOf(shed)));
    EXPECT_NEAR(shed.bounds.max.z, 9.0 + 0.2 * std::sqrt(2.0), 1e-6);
    EXPECT_NEAR(SolidVolume(shed), 60.0 * std::sqrt(2.0) * 0.2, 1e-6);
}

TEST(SlopedRoofs, AnyOutlineCloses) {
    const Edge tee{{0, 0, 0}, {15, 0, 0}, {15, 4, 0}, {9, 4, 0}, {9, 11, 0}, {5, 11, 0}, {5, 4, 0}, {0, 4, 0}};
    const Edge cross{{4, 0, 0}, {8, 0, 0}, {8, 4, 0}, {12, 4, 0}, {12, 8, 0}, {8, 8, 0}, {8, 12, 0}, {4, 12, 0}, {4, 8, 0}, {0, 8, 0}, {0, 4, 0}, {4, 4, 0}};
    const Edge slanted{{0, 0, 0}, {9, 1, 0}, {11, 7, 0}, {4, 5, 0}, {1, 9, 0}};
    const Edge square{{0, 0, 0}, {5, 0, 0}, {5, 5, 0}, {0, 5, 0}};
    const Edge you{{0, 0, 0}, {12, 0, 0}, {12, 9, 0}, {8, 9, 0}, {8, 3, 0}, {4, 3, 0}, {4, 9, 0}, {0, 9, 0}};
    int number = 0;
    for (const auto& outline : {kEll, tee, cross, slanted, square, you}) {
        for (const auto kind : {RoofKind::Hip, RoofKind::Gable}) {
            for (const bool isTurned : {false, true}) {
                SCOPED_TRACE(++number);
                Edge edge = outline;
                if (isTurned) {
                    std::reverse(edge.begin(), edge.end());
                }
                auto building = TwoLevels();
                const auto roof = Roof(building, edge, SlopesFor(edge, kind, 35.0), 0.4);
                const auto plan = FootprintArea(roof);
                EXPECT_TRUE(IsClosed(ShapeOf(roof)));
                EXPECT_NEAR(SolidVolume(roof), plan / std::cos(35.0 * 3.14159265358979 / 180.0) * 0.2, 1e-4);
            }
        }
    }
}

TEST(SlopedRoofs, TheOverhangGoesDownWithTheSlope) {
    auto building = TwoLevels();
    const auto roof = Roof(building, kRectangle, SlopesFor(kRectangle, RoofKind::Hip, 45.0), 0.5);
    EXPECT_NEAR(roof.bounds.min.x, -0.5, 1e-9);
    EXPECT_NEAR(roof.bounds.max.y, 6.5, 1e-9);
    EXPECT_NEAR(roof.bounds.min.z, 2.5, 1e-9); // So that the lower side meets the wall at the level
}

TEST(SlopedRoofs, DifferentSlopesMoveTheRidge) {
    auto building = TwoLevels();
    const auto roof = Roof(building, kRectangle, {45.0, 90.0, 26.56505117707799, 90.0});
    EXPECT_TRUE(IsClosed(ShapeOf(roof)));
    // One side rises by 1 and the other one by 0.5 for each meter: they meet after 2 of 6 m.
    double top = 0.0;
    double at = 0.0;
    for (const auto& p : ShapeOf(roof).points) {
        if (p.z > top) {
            top = p.z;
            at = p.y;
        }
    }
    EXPECT_NEAR(at, 2.0, 1e-6);
    EXPECT_NEAR(SolidVolume(roof), 0.2 * (20.0 * std::sqrt(2.0) + 40.0 * std::sqrt(1.25)), 1e-6);
}

TEST(SlopedRoofs, AHoleLiesWithinOneSide) {
    auto building = TwoLevels();
    auto roof = Roof(building, kRectangle, SlopesFor(kRectangle, RoofKind::Gable, 45.0));
    auto form = *roof.form;
    form.outline.push_back({{4, 1, 3}, {5, 1, 3}, {5, 2, 3}, {4, 2, 3}});
    ASSERT_TRUE(ChangeForm(building, "ROOF_1", form));
    const auto cut = *building.FindElement("ROOF_1");
    EXPECT_TRUE(IsClosed(ShapeOf(cut)));
    EXPECT_NEAR(SolidVolume(cut), 59.0 * std::sqrt(2.0) * 0.2, 1e-6);
    form.outline.back() = {{4, 2, 3}, {5, 2, 3}, {5, 4, 3}, {4, 4, 3}}; // Over the ridge
    EXPECT_FALSE(ChangeForm(building, "ROOF_1", form));
}

TEST(SlopedRoofs, RefusesWhatCannotClose) {
    auto building = TwoLevels();
    EXPECT_FALSE(AddSlopedRoof(building, "R", "Roof", "LVL_2", {kRectangle, {90, 90, 90, 90}}, "Wood"));
    EXPECT_FALSE(AddSlopedRoof(building, "R", "Roof", "LVL_2", {kRectangle, {30, 30}}, "Wood"));
    EXPECT_FALSE(AddSlopedRoof(building, "R", "Roof", "LVL_2", {kRectangle, {0, 30, 30, 30}}, "Wood"));
    EXPECT_TRUE(building.Elements().empty());
}

TEST(WallsUnderRoofs, GoUpToTheGable) {
    auto building = TwoLevels();
    AddWalls(building, {{0.1, 0.1, 0}, {9.9, 0.1, 0}, {9.9, 5.9, 0}, {0.1, 5.9, 0}});
    const auto edge = OuterEdgeOf(building, "LVL_1");
    ASSERT_EQ(edge.size(), 4U);
    EXPECT_NEAR(std::abs((edge[2].x - edge[0].x) * (edge[2].y - edge[0].y)), 60.0, 1e-6);
    const double before = SolidVolume(*building.FindElement("WALL_2"));
    Roof(building, edge, SlopesFor(edge, RoofKind::Gable, 45.0), 0.5);
    const auto attached = AttachWalls(building, "ROOF_1");
    ASSERT_TRUE(attached);
    EXPECT_EQ(attached.value, 4);
    const auto gable = *building.FindElement("WALL_2");
    EXPECT_TRUE(IsClosed(ShapeOf(gable)));
    EXPECT_NEAR(gable.bounds.max.z, 6.0, 1e-6);
    // A triangle over 6 m that is 3 m high. The mitered corners keep a little more than the straight wall.
    EXPECT_NEAR(SolidVolume(gable) - before, 6.0 * 3.0 / 2.0 * 0.2, 0.01);
    const auto eaves = *building.FindElement("WALL_1");
    EXPECT_TRUE(IsClosed(ShapeOf(eaves)));
    EXPECT_NEAR(eaves.bounds.max.z, 3.0, 1e-6);

    // A window in the gable, above the height of the wall
    ASSERT_TRUE(BimAuthoring::AddHostedOpening(building, "WALL_2", "WIN_1", "Window", IfcElementType::Window, 2.4, 3.2, 1.0, 1.0, "Glass"));
    UpdateShapes(building);
    const auto cut = *building.FindElement("WALL_2");
    EXPECT_TRUE(IsClosed(ShapeOf(cut)));
    EXPECT_NEAR(SolidVolume(gable) - SolidVolume(cut), 0.2, 1e-6);

    // A window that the slope cuts
    ASSERT_TRUE(BimAuthoring::AddHostedOpening(building, "WALL_2", "WIN_2", "Window", IfcElementType::Window, 0.4, 2.6, 1.5, 1.5, "Glass"));
    UpdateShapes(building);
    EXPECT_TRUE(IsClosed(ShapeOf(*building.FindElement("WALL_2"))));
    ASSERT_TRUE(building.RemoveElement("WIN_1") && building.RemoveElement("WIN_2"));
    DetachWalls(building, {"WALL_2"});
    EXPECT_NEAR(SolidVolume(*building.FindElement("WALL_2")), before, 1e-9);
}

TEST(WallsUnderRoofs, FollowTheRoofAndStayInTheFile) {
    auto building = TwoLevels();
    AddWalls(building, {{0.1, 0.1, 0}, {9.9, 0.1, 0}, {9.9, 5.9, 0}, {0.1, 5.9, 0}});
    Roof(building, kRectangle, SlopesFor(kRectangle, RoofKind::Gable, 45.0));
    ASSERT_TRUE(AttachWalls(building, "ROOF_1"));
    auto form = *building.FindElement("ROOF_1")->form;
    form.slopes = SlopesFor(kRectangle, RoofKind::Gable, 26.56505117707799);
    ASSERT_TRUE(ChangeForm(building, "ROOF_1", form));
    UpdateShapes(building);
    EXPECT_NEAR(building.FindElement("WALL_2")->bounds.max.z, 4.5, 1e-6);

    const auto again = IfcDocument::ParseIfc4(BuildingText().Write(building));
    ASSERT_TRUE(again) << again.error;
    const auto wall = again.value.FindElement("WALL_2");
    ASSERT_TRUE(wall);
    EXPECT_NEAR(SolidVolume(*wall), SolidVolume(*building.FindElement("WALL_2")), 1e-6);
    EXPECT_EQ(again.value.FindElement("ROOF_1")->form->slopes, form.slopes);
}

/// The walls of the examples and of older files are plain boxes.
TEST(WallsUnderRoofs, BoxesCarryARoofToo) {
    auto building = BimViewerSession::BuildGableHouseTemplate();
    ASSERT_TRUE(building.RemoveElement("ROOF_GABLE"));
    ASSERT_FALSE(building.FindElement("WALL_HE")->form);
    EXPECT_NEAR(WallTopOn(building, "LVL_1"), 3.0, 1e-9);
    const auto edge = OuterEdgeOf(building, "LVL_1");
    ASSERT_EQ(edge.size(), 4U);
    ASSERT_TRUE(AddSlopedRoof(building, "ROOF_1", "Roof", "LVL_1", {edge, SlopesFor(edge, RoofKind::Gable, 45.0), 0.0, 0.25, WallTopOn(building, "LVL_1")}, "Wood"));
    EXPECT_NEAR(building.FindElement("ROOF_1")->bounds.min.z, 3.0, 1e-6);
    const auto attached = AttachWalls(building, "ROOF_1");
    ASSERT_TRUE(attached);
    EXPECT_EQ(attached.value, 4);
    for (const char* id : {"WALL_HE", "WALL_HW"}) {
        const auto gable = *building.FindElement(id);
        EXPECT_NEAR(gable.bounds.max.z, 7.0, 0.01) << id;
        EXPECT_TRUE(IsClosed(ShapeOf(gable))) << id;
    }
    const auto eaves = *building.FindElement("WALL_HS");
    EXPECT_NEAR(eaves.bounds.max.z, 3.0, 1e-6);
    EXPECT_NEAR(SolidVolume(eaves), (10.0 * 3.0 - 0.9 * 2.1 - 2.0 * 1.7 * 1.2) * 0.2, 1e-6) << "without its door and windows";
    EXPECT_NEAR(WallTopOn(building, "LVL_1"), 3.0, 1e-9) << "not the top of the gable";
}

TEST(WallsUnderRoofs, TheOuterEdgeGoesAroundWallsThatOverlapInTheCorners) {
    auto building = TwoLevels();
    int count = 0;
    for (const auto& box : {Aabb3{{0, 0, 0}, {10, 0.2, 3}}, Aabb3{{0, 7.8, 0}, {10, 8, 3}}, Aabb3{{0, 0, 0}, {0.2, 8, 3}}, Aabb3{{9.8, 0, 0}, {10, 8, 3}}}) {
        IfcElement wall;
        wall.globalId = "BOX_" + std::to_string(++count);
        wall.type = IfcElementType::Wall;
        wall.levelGlobalId = "LVL_1";
        wall.bounds = box;
        building.AddElement(wall);
    }
    const auto edge = OuterEdgeOf(building, "LVL_1");
    ASSERT_EQ(edge.size(), 4U);
    EXPECT_NEAR(std::abs((edge[2].x - edge[0].x) * (edge[2].y - edge[0].y)), 80.0, 1e-6);
    EXPECT_TRUE(OuterEdgeOf(building, "LVL_2").empty());
}

TEST(Stairs, AStraightOneHasTheVolumeWorkedOutByHand) {
    auto building = TwoLevels();
    StairWish wish;
    wish.steps = 15;
    wish.tread = 0.3;
    wish.width = 1.0;
    wish.slab = 0.15;
    ASSERT_TRUE(AddStairs(building, "STAIR_1", "Stair", "LVL_1", "LVL_2", wish, "Concrete C30"));
    const auto stair = *building.FindElement("STAIR_1");
    EXPECT_TRUE(IsClosed(ShapeOf(stair)));
    const double slab = 0.15 * std::sqrt(0.3 * 0.3 + 0.2 * 0.2) / 0.3; // Measured upright
    EXPECT_NEAR(SolidVolume(stair), 4.5 * (0.1 + slab) - slab * slab * 0.3 / 0.2 / 2.0, 1e-9);
    EXPECT_NEAR(stair.bounds.max.z, 3.0, 1e-9);
}

TEST(Stairs, TurnedOnesHaveEqualStepsAndALanding) {
    for (const auto plan : {StairPlan::Quarter, StairPlan::Half}) {
        for (const bool left : {true, false}) {
            auto building = TwoLevels();
            StairWish wish;
            wish.plan = plan;
            wish.turnsLeft = left;
            wish.degrees = 30.0;
            wish.steps = 17;
            ASSERT_TRUE(AddStairs(building, "STAIR_1", "Stair", "LVL_1", "LVL_2", wish, "Concrete C30"));
            const auto sizes = StairSizesOf(*building.FindElement("STAIR_1"));
            ASSERT_TRUE(sizes);
            EXPECT_EQ(sizes->flights, 2);
            EXPECT_EQ(sizes->landings, 1);
            EXPECT_NEAR(sizes->tread, 0.28, 1e-9);
            EXPECT_NEAR(sizes->riser, 3.0 / 17.0, 1e-9);
            const auto rails = AddRailingsTo(building, "STAIR_1", {}, "Steel S235");
            ASSERT_TRUE(rails) << rails.error;
            EXPECT_EQ(rails.value.size(), 2U);
            for (const auto& id : rails.value) {
                const auto rail = *building.FindElement(id);
                EXPECT_NEAR(rail.bounds.max.z, 3.0 + 0.9 + 3.0 / 17.0, 1e-6);
                EXPECT_GT(SolidVolume(rail), 0.0);
            }
        }
    }
}

TEST(Stairs, TheCheckOfStairsMeasuresTheFlights) {
    auto building = TwoLevels();
    StairWish wish;
    wish.plan = StairPlan::Half;
    ASSERT_TRUE(AddStairs(building, "STAIR_1", "Stair", "LVL_1", "LVL_2", wish, "Concrete C30"));
    const auto checked = BimCodeCompliance::CheckStairCodeIbc(building);
    ASSERT_EQ(checked.size(), 1U);
    EXPECT_TRUE(checked.front().pass);
    EXPECT_EQ(StepsFor(3.0), 17);
}

TEST(Stairs, WiderOnesKeepTheDepthOfTheirSteps) {
    for (const auto plan : {StairPlan::Straight, StairPlan::Quarter, StairPlan::Half}) {
        for (const double width : {0.9, 1.6}) {
            StairWish wish;
            wish.plan = plan;
            wish.degrees = 30.0;
            auto form = StairForm(wish, 3.0);
            SetClimbWidth(form, width);
            wish.width = width;
            const auto wanted = StairForm(wish, 3.0);
            EXPECT_DOUBLE_EQ(form.width, width);
            ASSERT_EQ(form.line.size(), wanted.line.size());
            for (std::size_t i = 0; i < form.line.size(); ++i) {
                EXPECT_NEAR(form.line[i].x, wanted.line[i].x, 1e-9);
                EXPECT_NEAR(form.line[i].y, wanted.line[i].y, 1e-9);
            }
        }
    }
}

TEST(Stairs, RailingsFollowTheirStair) {
    auto building = TwoLevels();
    ASSERT_TRUE(AddStairs(building, "STAIR_1", "Stair", "LVL_1", "LVL_2", {}, "Concrete C30"));
    const auto rails = AddRailingsTo(building, "STAIR_1", {}, "Steel S235");
    ASSERT_TRUE(rails);
    auto form = *building.FindElement("STAIR_1")->form;
    form.width = 2.0;
    ASSERT_TRUE(ChangeForm(building, "STAIR_1", form));
    UpdateShapes(building);
    EXPECT_NEAR(building.FindElement(rails.value[0])->bounds.max.y, 1.0, 1e-6);
    EXPECT_NEAR(building.FindElement(rails.value[1])->bounds.min.y, -1.0, 1e-6);
}

TEST(Stairs, RefusesALineWithoutRoomForItsLanding) {
    auto building = TwoLevels();
    ASSERT_TRUE(AddStairs(building, "STAIR_1", "Stair", "LVL_1", "LVL_2", {}, "Concrete C30"));
    auto form = *building.FindElement("STAIR_1")->form;
    form.line = {{0, 0, 0}, {0.4, 0, 0}, {0.4, 5, 0}};
    EXPECT_FALSE(ChangeForm(building, "STAIR_1", form));
}

TEST(Ramps, RiseWithTheirLine) {
    auto building = TwoLevels();
    ASSERT_TRUE(AddRamp(building, "RAMP_1", "Ramp", "LVL_1", {{0, 0, 0}, {6, 0, 0}, {6, 6, 0}}, 1.2, 0.6, 0.15, "Concrete C30"));
    const auto ramp = *building.FindElement("RAMP_1");
    const auto sizes = StairSizesOf(ramp);
    ASSERT_TRUE(sizes);
    EXPECT_EQ(sizes->landings, 1);
    EXPECT_NEAR(sizes->slope, 0.6 / 10.8, 1e-9); // Without the landing
    EXPECT_NEAR(ramp.bounds.max.z, 0.6, 1e-9);
    const auto checked = BimCodeCompliance::CheckAdaCompliance(building);
    ASSERT_EQ(checked.size(), 1U);
    EXPECT_TRUE(checked.front().pass);
}

TEST(Railings, HavePostsAndBars) {
    auto building = TwoLevels();
    RailingSizes sizes;
    sizes.between = 1.0;
    ASSERT_TRUE(AddRailing(building, "RAIL_1", "Railing", "LVL_2", {{0, 0, 0}, {4, 0, 0}, {4, 3, 0}}, sizes, "Steel S235"));
    const auto rail = *building.FindElement("RAIL_1");
    EXPECT_TRUE(IsClosed(ShapeOf(rail)));
    EXPECT_NEAR(rail.bounds.min.z, 3.0, 1e-9);
    EXPECT_NEAR(rail.bounds.max.z, 3.9, 1e-9);
    const double mass = PartAmounts(building).MassOf(rail);
    EXPECT_GT(mass, 40.0); // For 7 m
    EXPECT_LT(mass, 140.0);
}

TEST(GlassWalls, ArePanesInFramesAndCloseRooms) {
    auto building = TwoLevels();
    AddWalls(building, {{0, 0, 0}, {6, 0, 0}, {6, 4, 0}, {0, 4, 0}});
    ASSERT_TRUE(building.RemoveElement("WALL_1"));
    ASSERT_TRUE(AddGlassWall(building, "GLASS_1", "Glass Wall", "LVL_1", {0, 0, 0}, {6, 0, 0}, {}, "Aluminum 6063-T5"));
    UpdateShapes(building);
    const auto wall = *building.FindElement("GLASS_1");
    EXPECT_TRUE(IsClosed(ShapeOf(wall)));
    const auto shares = PartAmounts(building).SharesOf(wall);
    ASSERT_EQ(shares.size(), 2U);
    // 5 panes by 2, each less wide and high than its field by one frame
    EXPECT_NEAR(shares[1].volume, 10.0 * (5.95 / 5.0 - 0.05) * (2.95 / 2.0 - 0.05) * 0.012, 1e-9);
    const auto room = AddRoomAround(building, "ROOM_1", "Room", "LVL_1", {3, 2, 0}, 2.7);
    ASSERT_TRUE(room) << room.error;
    EXPECT_NEAR(FootprintArea(*building.FindElement("ROOM_1")), 5.8 * 3.85, 0.03);
}

TEST(Ceilings, HangBelowTheLevelAbove) {
    auto building = TwoLevels();
    ASSERT_TRUE(AddCeiling(building, "CEIL_1", "Ceiling", "LVL_1", {kRectangle}, 2.5, 0.0125, "Gypsum Plaster"));
    const auto ceiling = *building.FindElement("CEIL_1");
    EXPECT_NEAR(ceiling.bounds.min.z, 2.5, 1e-9);
    EXPECT_NEAR(SolidVolume(ceiling), 0.75, 1e-9);
}

TEST(NewKindsOfParts, StayInTheFile) {
    auto building = TwoLevels();
    ASSERT_TRUE(AddStairs(building, "STAIR_1", "Stair", "LVL_1", "LVL_2", {StairPlan::Half}, "Concrete C30"));
    ASSERT_TRUE(AddRailingsTo(building, "STAIR_1", {}, "Steel S235"));
    ASSERT_TRUE(AddRamp(building, "RAMP_1", "Ramp", "LVL_1", {{20, 0, 0}, {26, 0, 0}}, 1.2, 0.5, 0.15, "Concrete C30"));
    ASSERT_TRUE(AddGlassWall(building, "GLASS_1", "Glass Wall", "LVL_1", {0, 9, 0}, {6, 9, 0}, {}, "Aluminum 6063-T5"));
    ASSERT_TRUE(AddCeiling(building, "CEIL_1", "Ceiling", "LVL_1", {kRectangle}, 2.5, 0.0125, "Gypsum Plaster"));
    const auto again = IfcDocument::ParseIfc4(BuildingText().Write(building));
    ASSERT_TRUE(again) << again.error;
    for (const auto& part : building.Elements()) {
        const auto read = again.value.FindElement(part.globalId);
        ASSERT_TRUE(read) << part.globalId;
        EXPECT_EQ(read->type, part.type) << part.globalId;
        ASSERT_TRUE(read->form) << part.globalId;
        EXPECT_EQ(read->form->steps, part.form->steps);
        EXPECT_EQ(read->form->line.size(), part.form->line.size());
        EXPECT_NEAR(SolidVolume(*read), SolidVolume(part), 1e-5) << part.globalId;
    }
}
