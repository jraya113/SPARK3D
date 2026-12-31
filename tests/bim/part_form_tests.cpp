// The lines and outlines of parts, and the shapes that are made from them: joints of walls, openings, and any outline.
#include "spark3d/bim/authoring.hpp"
#include "spark3d/bim/bim_constraints.hpp"
#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/building_requests.hpp"
#include "spark3d/bim/building_text.hpp"
#include "spark3d/bim/element_shape.hpp"
#include "spark3d/bim/part_amounts.hpp"
#include "spark3d/bim/part_form.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <cmath>
#include <iostream>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace {

using namespace spark3d::bim;

constexpr double kThick = 0.2;
constexpr double kHigh = 3.0;

void Wall(IfcDocument& doc, const std::string& id, const Vec3& from, const Vec3& to, double thickness = kThick, double height = kHigh) {
    ASSERT_TRUE(BimAuthoring::AddWallBetween(doc, id, id, "LVL_1", from, to, thickness, height, "Brick").ok);
}

/// Walls along a closed line, named W0, W1 and so on
void Walls(IfcDocument& doc, const std::vector<Vec3>& corners) {
    for (std::size_t i = 0; i < corners.size(); ++i) {
        Wall(doc, "W" + std::to_string(i), corners[i], corners[(i + 1) % corners.size()]);
    }
}

double Volume(const IfcDocument& doc, const std::string& id) {
    return PartAmounts(doc).VolumeOf(*doc.FindElement(id));
}

double AllWalls(const IfcDocument& doc) {
    double sum = 0.0;
    for (const auto& each : doc.Elements()) {
        sum += each.type == IfcElementType::Wall ? PartAmounts(doc).VolumeOf(each) : 0.0;
    }
    return sum;
}

/// The faces of a closed shape point in all directions alike
void ExpectClosed(const IfcElement& part) {
    const auto mesh = ShapeOf(part);
    Vec3 sum;
    for (const auto& t : mesh.triangles) {
        const Vec3& a = mesh.points[t[0]];
        const Vec3& b = mesh.points[t[1]];
        const Vec3& c = mesh.points[t[2]];
        sum.x += (b.y - a.y) * (c.z - a.z) - (b.z - a.z) * (c.y - a.y);
        sum.y += (b.z - a.z) * (c.x - a.x) - (b.x - a.x) * (c.z - a.z);
        sum.z += (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
    }
    EXPECT_NEAR(std::hypot(sum.x, sum.y, sum.z), 0.0, 1e-9) << part.globalId;
}

/// An L with one slanted wall of 5 m. The middles of its walls are 40 m long together.
const std::vector<Vec3> kHouse{{0, 0, 0}, {12, 0, 0}, {12, 5, 0}, {7, 5, 0}, {4, 9, 0}, {0, 9, 0}};

TEST(PartFormTest, AHouseWithASlantedWallHasTheVolumeWorkedOutByHand) {
    auto doc = EmptyBuilding("House");
    Walls(doc, kHouse);
    UpdateShapes(doc);
    // With joints, a closed ring of walls covers exactly its middle line times its thickness.
    EXPECT_NEAR(AllWalls(doc), 40.0 * kThick * kHigh, 1e-6);
    ASSERT_TRUE(BimAuthoring::AddHostedOpening(doc, "W3", "D", "Door", IfcElementType::Door, 1.0, 0.0, 0.9, 2.1).ok) << "in the slanted wall";
    ASSERT_TRUE(BimAuthoring::AddHostedOpening(doc, "W3", "V", "Window", IfcElementType::Window, 2.5, 0.9, 1.2, 1.2).ok);
    UpdateShapes(doc);
    EXPECT_NEAR(Volume(doc, "W3"), (5.0 * kHigh - 0.9 * 2.1 - 1.2 * 1.2) * kThick, 1e-6 + 0.2) << "about, because of the joints";
    EXPECT_NEAR(AllWalls(doc), (40.0 * kHigh - 0.9 * 2.1 - 1.2 * 1.2) * kThick, 1e-6);
    for (const auto& each : doc.Elements()) {
        ExpectClosed(each);
    }
    const auto door = *doc.FindElement("D");
    EXPECT_NEAR(SolidVolume(door), 0.9 * 2.1 * kThick, 1e-9);
    EXPECT_NEAR(door.bounds.Center().x, 7.0 - 1.45 * 0.6, 1e-9);
    EXPECT_NEAR(door.bounds.Center().y, 5.0 + 1.45 * 0.8, 1e-9);
}

TEST(PartFormTest, AWallThatEndsAtAnotherOneEndsAtItsFace) {
    auto doc = EmptyBuilding("House");
    Wall(doc, "LONG", {0, 0, 0}, {10, 0, 0}, 0.4);
    Wall(doc, "INNER", {4, 0, 0}, {4, 5, 0});
    Wall(doc, "SLANTED", {7, 0, 0}, {10, 4, 0});
    UpdateShapes(doc);
    EXPECT_NEAR(Volume(doc, "LONG"), 10.0 * 0.4 * kHigh, 1e-9) << "goes through";
    EXPECT_NEAR(Volume(doc, "INNER"), (5.0 - 0.2) * kThick * kHigh, 1e-9);
    EXPECT_NEAR(doc.FindElement("INNER")->bounds.min.y, 0.2, 1e-9);
    EXPECT_NEAR(Volume(doc, "SLANTED"), (5.0 - 0.2 / 0.8) * kThick * kHigh, 1e-9);
    EXPECT_NEAR(doc.FindElement("SLANTED")->bounds.min.y, 0.2, 1e-9);
}

TEST(PartFormTest, ThreeWallsAndAStraightLineMeetWithoutGaps) {
    auto doc = EmptyBuilding("House");
    Wall(doc, "A", {0, 0, 0}, {5, 0, 0});
    Wall(doc, "B", {5, 0, 0}, {10, 0, 0});
    Wall(doc, "C", {5, 0, 0}, {5, 4, 0});
    UpdateShapes(doc);
    // A and B cover 10 m together, and C goes on from their face. The corner between them is shared without a rest.
    EXPECT_NEAR(AllWalls(doc), (10.0 + 4.0 - 0.1) * kThick * kHigh, 1e-9);
    EXPECT_NEAR(Volume(doc, "A"), Volume(doc, "B"), 1e-9);
}

TEST(PartFormTest, ASharpCornerIsCutOffAndAHigherWallGoesOn) {
    auto sharp = EmptyBuilding("House");
    Wall(sharp, "A", {0, 0, 0}, {5, 0, 0});
    Wall(sharp, "B", {0, 0, 0}, {5, 0.8, 0});
    UpdateShapes(sharp);
    EXPECT_GT(sharp.FindElement("A")->bounds.min.x, -0.5) << "no long tip";
    ExpectClosed(*sharp.FindElement("A"));
    ExpectClosed(*sharp.FindElement("B"));

    auto steps = EmptyBuilding("House");
    Wall(steps, "HIGH", {0, 0, 0}, {5, 0, 0}, 0.2, 3.0);
    Wall(steps, "LOW", {0, 0, 0}, {0, 5, 0}, 0.2, 1.0);
    UpdateShapes(steps);
    EXPECT_NEAR(steps.FindElement("HIGH")->bounds.min.x, -0.1, 1e-9);
    EXPECT_NEAR(steps.FindElement("LOW")->bounds.min.y, 0.1, 1e-9);
}

TEST(PartFormTest, FloorsAndRoomsTakeAnyOutline) {
    auto doc = EmptyBuilding("House");
    const std::vector<Vec3> hole{{1, 1, 0}, {3, 1, 0}, {3, 2, 0}, {1, 2, 0}};
    ASSERT_TRUE(BimAuthoring::AddOutline(doc, "F", "Floor", "LVL_1", IfcElementType::Slab, {kHouse, hole}, 0.25).ok);
    ASSERT_TRUE(BimAuthoring::AddOutline(doc, "R", "Room", "LVL_1", IfcElementType::Space, {kHouse}, 2.7).ok);
    // 12 x 5 below, and 4 x 4 with a triangle of 3 x 4 above
    const double area = 60.0 + 16.0 + 6.0;
    EXPECT_NEAR(SolidVolume(*doc.FindElement("F")), (area - 2.0) * 0.25, 1e-9);
    EXPECT_NEAR(doc.FindElement("F")->bounds.max.z, 0.0, 1e-9) << "its top is the level";
    EXPECT_NEAR(FootprintArea(*doc.FindElement("R")), area, 1e-9);
    ExpectClosed(*doc.FindElement("F"));
    const auto add = [&](std::vector<std::vector<Vec3>> outline) { return BimAuthoring::AddOutline(doc, "X", "X", "LVL_1", IfcElementType::Slab, std::move(outline), 0.2).ok; };
    EXPECT_FALSE(add({{{0, 0, 0}, {1, 1, 0}, {1, 0, 0}, {0, 1, 0}}})) << "crosses itself";
    EXPECT_FALSE(add({kHouse, {{20, 1, 0}, {21, 1, 0}, {21, 2, 0}}})) << "a hole outside";
    EXPECT_FALSE(add({{{0, 0, 0}, {1, 1, 0}}}));
    EXPECT_FALSE(add({}));
}

TEST(PartFormTest, OutlinesAreFoundInLines) {
    std::vector<FlatLine> lines{{{5, 5, 0}, {6, 5, 0}}}; // A loose one
    for (std::size_t i = 0; i < kHouse.size(); ++i) {
        const Vec3& a = kHouse[(i * 5) % 6]; // In another order, and some the other way around
        const Vec3& b = kHouse[(i * 5 + 1) % 6];
        lines.push_back(i % 2 == 0 ? FlatLine{a, b} : FlatLine{b, a});
    }
    for (const auto& [a, b] : {std::pair{Vec3{1, 1, 0}, Vec3{2, 1, 0}}, std::pair{Vec3{2, 1, 0}, Vec3{2, 2, 0}}, std::pair{Vec3{1, 1, 0}, Vec3{2, 2, 0}}}) {
        lines.push_back({a, b});
    }
    const auto found = OutlinesFrom(lines);
    ASSERT_EQ(found.size(), 2U);
    EXPECT_EQ(found[0].size(), 6U) << "the largest first";
    EXPECT_EQ(found[1].size(), 3U);
}

TEST(PartFormTest, TheFileKeepsLinesOutlinesAndJoints) {
    auto doc = EmptyBuilding("House");
    Walls(doc, kHouse);
    ASSERT_TRUE(BimAuthoring::AddHostedOpening(doc, "W3", "D", "Door", IfcElementType::Door, 1.0, 0.0, 0.9, 2.1).ok);
    ASSERT_TRUE(BimAuthoring::AddOutline(doc, "F", "Floor", "LVL_1", IfcElementType::Slab, {kHouse, {{1, 1, 0}, {3, 1, 0}, {3, 2, 0}}}, 0.25).ok);
    ASSERT_TRUE(BimAuthoring::AddMepRun(doc, "DUCT", "LVL_1", IfcElementType::Duct, {{0, 0, 1}, {3, 0, 1.5}}, 0.3, 0.2).ok);
    UpdateShapes(doc);
    const auto text = doc.SerializeIfc4();
    ASSERT_TRUE(text.ok);
    const auto back = IfcDocument::ParseIfc4(text.value);
    ASSERT_TRUE(back.ok) << back.error;
    ASSERT_EQ(back.value.Elements().size(), doc.Elements().size());
    for (const auto& each : doc.Elements()) {
        const auto read = back.value.FindElement(each.globalId);
        ASSERT_TRUE(read && read->form) << each.globalId;
        EXPECT_NEAR(SolidVolume(*read), SolidVolume(each), 1e-6) << each.globalId;
        EXPECT_EQ(TextOf(*read->form), TextOf(*each.form)) << each.globalId;
    }

    // Without what SPARK3D notes, as another program would write it, the shapes are there too.
    auto plain = text.value;
    for (const std::string word : {"'Line'", "'Outline'"}) {
        for (std::size_t at = 0; (at = plain.find(word, at)) != std::string::npos;) {
            plain.replace(at, word.size(), "'Nothing'");
        }
    }
    const auto other = IfcDocument::ParseIfc4(plain);
    ASSERT_TRUE(other.ok) << other.error;
    EXPECT_FALSE(other.value.FindElement("W3")->form);
    EXPECT_NEAR(SolidVolume(*other.value.FindElement("F")), SolidVolume(*doc.FindElement("F")), 1e-6);
    EXPECT_EQ(other.value.FindElement("D")->hostGlobalId, "W3");
}

TEST(PartFormTest, APartThatAnotherProgramMovedStaysThere) {
    auto doc = EmptyBuilding("House");
    Wall(doc, "W", {0, 0, 0}, {5, 0, 0});
    auto text = doc.SerializeIfc4().value;
    const std::string line = "'0 0 0 5 0 0'";
    const auto at = text.find(line);
    ASSERT_NE(at, std::string::npos) << text;
    text.replace(at, line.size(), "'0 2 0 5 2 0'");
    const auto back = IfcDocument::ParseIfc4(text);
    ASSERT_TRUE(back.ok);
    EXPECT_NEAR(back.value.FindElement("W")->bounds.Center().y, 0.0, 1e-9) << "the shape in the file counts";
    EXPECT_FALSE(back.value.FindElement("W")->form);
}

TEST(PartFormTest, DamagedTextsAreNoForm) {
    EXPECT_TRUE(FormFrom({{"Line", "0 0 0 5 0 0"}, {"Width", "0.2"}, {"Height", "3"}}));
    for (const std::string line : {"", "0 0 0", "0 0 0 5 0", "0 0 0 0 0 0", "0 0 0 x 0 0", "0 0 0 1e300 0 0", "nan 0 0 1 0 0"}) {
        EXPECT_FALSE(FormFrom({{"Line", line}, {"Width", "0.2"}, {"Height", "3"}})) << line;
    }
    EXPECT_FALSE(FormFrom({{"Line", "0 0 0 5 0 0"}, {"Width", "0.2"}}));
    EXPECT_FALSE(FormFrom({{"Outline", "0 0 0 1 0 0"}, {"Height", "3"}}));
    EXPECT_FALSE(FormFrom({{"Outline", ";"}, {"Height", "3"}}));
    EXPECT_FALSE(FormFrom({{"Height", "3"}}));
}

TEST(PartFormTest, FormsFollowTheirBounds) {
    auto doc = EmptyBuilding("House", 2);
    Walls(doc, kHouse);
    ASSERT_TRUE(BimAuthoring::AddHostedOpening(doc, "W3", "D", "Door", IfcElementType::Door, 1.0, 0.0, 0.9, 2.1).ok);
    UpdateShapes(doc);
    ASSERT_TRUE(MovePart(doc, "W3", {1, 2, 0.5}).ok);
    EXPECT_NEAR(doc.FindElement("W3")->form->line[0].x, 8.0, 1e-9);
    EXPECT_NEAR(PlaceIn(*doc.FindElement("W3"), *doc.FindElement("D"))->offset, 1.0, 1e-9) << "the door went along";
    ASSERT_TRUE(MovePart(doc, "D", {-0.6, 0.8, 0}).ok);
    EXPECT_NEAR(PlaceIn(*doc.FindElement("W3"), *doc.FindElement("D"))->offset, 2.0, 1e-9);
    EXPECT_FALSE(MovePart(doc, "D", {-6, 8, 0}).ok);
    const auto copy = CopyPart(doc, "W3", {}, "LVL_2");
    ASSERT_TRUE(copy.ok);
    EXPECT_NEAR(doc.FindElement(copy.value)->form->line[0].z, 3.5, 1e-9);
    BimConstraints::AdjustLevelElevation(doc, "LVL_1", 0.25);
    EXPECT_NEAR(doc.FindElement("W0")->form->line[0].z, 0.25, 1e-9);
    const auto mirrored = BimConstraints::MirrorElement(doc, "W1", 'x', 0.0);
    UpdateShapes(doc);
    EXPECT_NEAR(doc.FindElement(mirrored)->form->line[0].x, -12.0, 1e-9);
    for (const auto& each : doc.Elements()) {
        ExpectClosed(each);
    }
}

TEST(PartFormTest, AWallIsMadeLongerAndItsDoorStays) {
    auto doc = EmptyBuilding("House");
    Wall(doc, "W", {0, 0, 0}, {3, 4, 0});
    ASSERT_TRUE(BimAuthoring::AddHostedOpening(doc, "W", "D", "Door", IfcElementType::Door, 1.0, 0.0, 0.9, 2.1).ok);
    auto form = *doc.FindElement("W")->form;
    form.line[1] = {0, 8, 0};
    form.width = 0.3;
    ASSERT_TRUE(ChangeForm(doc, "W", form).ok);
    UpdateShapes(doc);
    EXPECT_NEAR(doc.FindElement("D")->bounds.min.y, 1.0, 1e-9);
    EXPECT_NEAR(doc.FindElement("D")->bounds.SizeX(), 0.3, 1e-9);
    form.line[1] = {0, 1.5, 0};
    EXPECT_FALSE(ChangeForm(doc, "W", form).ok) << "the door would not fit";
    EXPECT_NEAR(doc.FindElement("W")->bounds.SizeY(), 8.0, 1e-9) << "nothing has changed";
}

TEST(PartFormTest, FormsAreReadFromSimpleShapes) {
    IfcElement wall;
    wall.type = IfcElementType::Wall;
    SetForm(wall, RunForm({1, 1, 0}, {4, 5, 0}, 0.24, 2.5));
    wall.form.reset(); // As from another program
    const auto form = FormOf(wall);
    ASSERT_TRUE(form);
    EXPECT_NEAR(form->line[0].x, 1.0, 1e-6);
    EXPECT_NEAR(form->line[1].y, 5.0, 1e-6);
    EXPECT_NEAR(form->width, 0.24, 1e-6);
    IfcElement floor;
    floor.type = IfcElementType::Slab;
    SetForm(floor, AreaForm({kHouse, {{1, 1, 0}, {3, 1, 0}, {3, 2, 0}}}, 0.3));
    floor.form.reset();
    const auto area = FormOf(floor);
    ASSERT_TRUE(area);
    ASSERT_EQ(area->outline.size(), 2U);
    EXPECT_EQ(area->outline[0].size(), 6U);
    wall.type = IfcElementType::Generic;
    EXPECT_FALSE(FormOf(wall));
}

/// The IDs of new parts end with random signs.
static const IfcElement& PartNamed(const IfcDocument& building, const char* name) {
    const auto& parts = building.Elements();
    const auto found = std::find_if(parts.begin(), parts.end(), [name](const auto& each) { return each.name == name; });
    static const IfcElement none;
    EXPECT_NE(found, parts.end()) << name;
    return found == parts.end() ? none : *found;
}

TEST(PartFormTest, AssistantsUseOutlinesAndChangeParts) {
    IfcDocument doc = EmptyBuilding("House");
    const auto made = ChangeBuilding(doc, R"([
        {"do": "wall", "name": "A", "from": [0, 0], "to": [5000, 0]},
        {"do": "wall", "name": "B", "from": [5000, 0], "to": [8000, 4000]},
        {"do": "door", "name": "D", "wall": "B", "offset": 1000},
        {"do": "floor", "name": "F", "outline": [[0, 0], [5000, 0], [8000, 4000], [0, 4000]], "holes": [[[1000, 1000], [2000, 1000], [2000, 2000]]]},
        {"do": "set", "part": "B", "to": [5000, 6000], "thickness": 300},
        {"do": "set", "part": "D", "offset": 3000, "width": 1200}])");
    ASSERT_TRUE(made.ok) << made.error;
    EXPECT_NEAR(SolidVolume(PartNamed(doc, "F")), (26.0 - 0.5) * 0.25, 1e-9);
    EXPECT_NEAR(PartNamed(doc, "D").bounds.min.y, 3.0, 1e-9);
    EXPECT_NEAR(PartNamed(doc, "D").bounds.SizeY(), 1.2, 1e-9);
    EXPECT_NEAR(PartNamed(doc, "A").bounds.max.x, 5.15, 1e-9) << "joined";
    EXPECT_NE(DescribeBuilding(doc).find("\"holes\""), std::string::npos);
    EXPECT_FALSE(ChangeBuilding(doc, R"([{"do": "set", "part": "F", "from": [0, 0]}])").ok);
    EXPECT_FALSE(ChangeBuilding(doc, R"([{"do": "set", "part": "A", "outline": [[0, 0]]}])").ok);
    EXPECT_FALSE(ChangeBuilding(doc, R"([{"do": "floor", "outline": [[0, 0], 5]}])").ok);
}

TEST(BuildingTextTest, AChangeGivesTheSameBuildingAsANewFile) {
    auto doc = EmptyBuilding("House", 2);
    Walls(doc, kHouse);
    ASSERT_TRUE(BimAuthoring::AddHostedOpening(doc, "W3", "D", "Door", IfcElementType::Door, 1.0, 0.0, 0.9, 2.1).ok);
    ASSERT_TRUE(BimAuthoring::AddRoomSpace(doc, "R", "Room", "LVL_1", 0, 0, 3, 3).ok);
    UpdateShapes(doc);
    BuildingText text;
    const auto check = [&](const char* what) {
        const auto kept = text.Write(doc);
        ASSERT_TRUE(IfcDocument::ValidateIfc4Text(kept).ok) << what << ": " << IfcDocument::ValidateIfc4Text(kept).error;
        const auto a = IfcDocument::ParseIfc4(kept);
        const auto b = IfcDocument::ParseIfc4(doc.SerializeIfc4().value);
        ASSERT_TRUE(a.ok && b.ok) << what;
        ASSERT_EQ(a.value.Elements().size(), doc.Elements().size()) << what;
        EXPECT_EQ(a.value.Levels(), b.value.Levels()) << what;
        EXPECT_EQ(a.value.FamilyTypes(), b.value.FamilyTypes()) << what;
        for (std::size_t i = 0; i < a.value.Elements().size(); ++i) {
            auto x = a.value.Elements()[i];
            auto y = *b.value.FindElement(x.globalId);
            EXPECT_NEAR(SolidVolume(x), SolidVolume(y), 1e-9) << what << " " << x.globalId;
            x.shape = y.shape = nullptr;
            EXPECT_TRUE(x == y) << what << " " << x.globalId;
        }
        // No ID and no step number is there twice.
        std::set<std::string> steps;
        std::set<std::string> ids;
        std::istringstream lines(kept);
        for (std::string line; std::getline(lines, line);) {
            if (line.starts_with('#')) {
                EXPECT_TRUE(steps.insert(line.substr(0, line.find('='))).second) << what << line;
                if (const auto at = line.find("('"); at != std::string::npos && line.find('\'', at + 2) == at + 24 && line.compare(at + 25, 2, ",$") == 0) {
                    EXPECT_TRUE(ids.insert(line.substr(at + 2, 22)).second) << what << line;
                }
            }
        }
        EXPECT_GT(ids.size(), 10U);
    };
    check("new");
    check("the same");
    ASSERT_TRUE(MovePart(doc, "W1", {1, 0, 0}).ok);
    UpdateShapes(doc);
    check("moved");
    ASSERT_TRUE(CopyPart(doc, "W3", {}, "LVL_2").ok);
    UpdateShapes(doc);
    check("copied");
    ASSERT_TRUE(doc.RemoveElement("W3"));
    UpdateShapes(doc);
    check("deleted");
    auto type = doc.FamilyTypes().front();
    type.materialName = "Wood";
    ASSERT_TRUE(doc.UpdateFamilyType(type));
    check("another type");
    doc.AddLevel({"LVL_3", "Attic", 6.0});
    check("another level");
    doc.EditElements()[0].familyTypeId = "none";
    check("no type");
}

TEST(PartFormTest, ManyWallsAreJoinedFastAndKeepTheirShapes) {
    auto doc = EmptyBuilding("House");
    constexpr int kSide = 70; // 9,940 walls in a grid
    for (int i = 0; i <= kSide; ++i) {
        for (int j = 0; j <= kSide; ++j) {
            const Vec3 at{i * 4.0, j * 4.0, 0};
            for (const Vec3& to : {Vec3{at.x + 4.0, at.y, 0}, Vec3{at.x, at.y + 4.0, 0}}) {
                if (to.x <= kSide * 4.0 && to.y <= kSide * 4.0) {
                    IfcElement wall;
                    wall.globalId = std::to_string(doc.Elements().size());
                    wall.type = IfcElementType::Wall;
                    SetForm(wall, RunForm(at, to, kThick, kHigh));
                    doc.AddElement(wall);
                }
            }
        }
    }
    const auto start = std::chrono::steady_clock::now();
    UpdateShapes(doc);
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    std::cout << "[ TIME ] " << doc.Elements().size() << " walls joined in " << seconds << " s\n";
    EXPECT_LT(seconds, 5.0);
    BuildingText text;
    (void)text.Write(doc);
    const auto before = doc.Elements()[100].shape;
    ASSERT_TRUE(before);
    ASSERT_TRUE(MovePart(doc, "9000", {0, 0, 1}).ok);
    UpdateShapes(doc);
    EXPECT_EQ(doc.Elements()[100].shape, before) << "a part far away is not made again";
    const auto again = std::chrono::steady_clock::now();
    const auto size = text.Write(doc).size();
    std::cout << "[ TIME ] " << size / 1000000 << " MB written in " << std::chrono::duration<double>(std::chrono::steady_clock::now() - again).count() << " s\n";
}

} // namespace
