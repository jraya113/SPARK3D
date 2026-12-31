// Heat loss, daylight and sun of rooms
#include "spark3d/bim/authoring.hpp"
#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/building_types.hpp"
#include "spark3d/bim/gbxml_writer.hpp"
#include "spark3d/bim/heat_loss.hpp"
#include "spark3d/bim/part_form.hpp"
#include "spark3d/bim/room_light.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <numbers>

using namespace spark3d::bim;

namespace {

constexpr double kWall = 0.3;

/// One or two rooms of 5 x 4 x 2.5 m inside, side by side along X, with a floor on the ground, a flat roof and a wall between
IfcDocument Box(int rooms, bool hasWindow = true) {
    auto building = EmptyBuilding("Box", 1, 3.0);
    const double length = rooms * 5.0 + (rooms - 1) * kWall;
    const auto wall = [&](const char* id, double x0, double y0, double x1, double y1) {
        IfcElement part{id, id, IfcElementType::Wall, IfcDiscipline::Architecture, "LVL_1", "", "Brick", "", BimPhase::NewConstruction, {}, {}};
        SetForm(part, RunForm({x0, y0, 0}, {x1, y1, 0}, kWall, 2.5));
        building.AddElement(part);
    };
    wall("S", -kWall, -kWall / 2, length + kWall, -kWall / 2);
    wall("N", -kWall, 4 + kWall / 2, length + kWall, 4 + kWall / 2);
    wall("W", -kWall / 2, -kWall, -kWall / 2, 4 + kWall);
    wall("E", length + kWall / 2, -kWall, length + kWall / 2, 4 + kWall);
    if (rooms == 2) {
        wall("M", 5 + kWall / 2, 0, 5 + kWall / 2, 4);
    }
    const auto plate = [&](const char* id, IfcElementType type, double z, double thick) {
        IfcElement part{id, id, type, IfcDiscipline::Architecture, "LVL_1", "", "Concrete", "", BimPhase::NewConstruction, {}, {}};
        SetForm(part, AreaForm({{{-kWall, -kWall, z}, {length + kWall, -kWall, z}, {length + kWall, 4 + kWall, z}, {-kWall, 4 + kWall, z}}}, thick));
        building.AddElement(part);
    };
    plate("FLOOR", IfcElementType::Slab, -0.2, 0.2);
    plate("ROOF", IfcElementType::Roof, 2.5, 0.2);
    for (int i = 0; i < rooms; ++i) {
        const std::string id = "ROOM_" + std::to_string(i + 1);
        EXPECT_TRUE(BimAuthoring::AddRoomSpace(building, id, "Room " + std::to_string(i + 1), "LVL_1", i * (5 + kWall), 0, i * (5 + kWall) + 5, 4, 2.5, 1));
    }
    if (hasWindow) {
        IfcElement window{"WINDOW", "Window", IfcElementType::Window, IfcDiscipline::Architecture, "LVL_1", "S", "Glass", "", BimPhase::NewConstruction, {{1.5, -kWall, 0.85}, {3.5, 0.0, 2.35}}, {}};
        window.properties[kTransmittance] = "1.1";
        building.AddElement(window);
    }
    UpdateShapes(building);
    return building;
}

const EnvelopeFace* FaceOf(const RoomEnvelope& room, const Vec3& out) {
    for (const auto& face : room.faces) {
        if (std::abs(face.out.x - out.x) + std::abs(face.out.y - out.y) + std::abs(face.out.z - out.z) < 1e-9) {
            return &face;
        }
    }
    return nullptr;
}

} // namespace

TEST(Energy, EachFaceOfARoomKnowsWhatIsBehindIt) {
    const auto building = Box(2);
    const auto found = EnvelopesOf(building);
    ASSERT_TRUE(found) << found.error;
    ASSERT_EQ(found.value.rooms.size(), 2U);
    const auto& room = found.value.rooms[0];
    EXPECT_EQ(room.faces.size(), 6U);
    const auto* south = FaceOf(room, {0, -1, 0});
    ASSERT_NE(south, nullptr);
    EXPECT_EQ(south->behind, Behind::Outside);
    EXPECT_NEAR(south->area, 12.5, 1e-9);
    ASSERT_EQ(south->patches.size(), 2U);
    const auto& glass = south->patches[0].kind == IfcElementType::Window ? south->patches[0] : south->patches[1];
    EXPECT_NEAR(glass.area, 3.0, 0.3); // The lines are a quarter of a meter apart.
    EXPECT_NEAR(glass.u, 1.1, 1e-9);
    const auto* east = FaceOf(room, {1, 0, 0});
    EXPECT_EQ(east->behind, Behind::Room);
    EXPECT_EQ(east->room, "ROOM_2");
    EXPECT_EQ(FaceOf(room, {0, 0, -1})->behind, Behind::Ground);
    EXPECT_EQ(FaceOf(room, {0, 0, 1})->behind, Behind::Outside);
    EXPECT_FALSE(EnvelopesOf(EmptyBuilding("Nothing")));
}

TEST(Energy, HeatLossIsAreaTimesUTimesTheDifference) {
    auto building = Box(1, false);
    ASSERT_TRUE(building.Elements().front().form);
    const std::vector<TypeLayer> layers{{"Masonry", 0.1}, {"Mineral Wool", 0.2}};
    const double resistance = HeatResistanceOf(layers);
    ASSERT_GT(resistance, 1.0) << "Both materials are in the library.";
    IfcFamilyType type;
    type.typeId = "INSULATED";
    type.typeName = "Insulated";
    type.category = IfcElementType::Wall;
    SetLayers(type, layers);
    ASSERT_TRUE(StoreType(building, type));
    ASSERT_TRUE(ApplyType(building, {"S", "N", "W", "E"}, "INSULATED"));
    const auto envelopes = EnvelopesOf(building);
    ASSERT_TRUE(envelopes);
    const auto heat = HeatLossOf(building, envelopes.value, {-10.0, 10.0, 20.0, 0.5, 0.05});
    ASSERT_EQ(heat.size(), 1U);
    const double u = 1.0 / (0.13 + resistance + 0.04) + 0.05;
    EXPECT_NEAR(heat[0].walls, 45.0 * u * 30.0, 1e-6); // 2 x (5 + 4) x 2.5 m2
    EXPECT_NEAR(heat[0].air, 0.34 * 0.5 * 50.0 * 30.0, 1e-6);
    EXPECT_EQ(heat[0].windows, 0.0);
    EXPECT_GT(heat[0].roof, 0.0);
    EXPECT_GT(heat[0].floor, 0.0);
}

TEST(Energy, WarmRoomsHeatTheirNeighbors) {
    auto building = Box(2);
    auto bath = *building.FindElement("ROOM_2");
    bath.properties[kRoomTemperature] = "24";
    building.UpdateElement(bath);
    const auto envelopes = EnvelopesOf(building);
    ASSERT_TRUE(envelopes);
    const auto heat = HeatLossOf(building, envelopes.value, {});
    const auto* between = FaceOf(envelopes.value.rooms[0], {1, 0, 0});
    const auto* back = FaceOf(envelopes.value.rooms[1], {-1, 0, 0});
    ASSERT_EQ(between->patches.size(), 1U);
    EXPECT_NEAR(between->patches[0].u, back->patches[0].u, 1e-12);
    EXPECT_NEAR(heat[1].temperature, 24.0, 1e-12);
    // What the bath loses into the room, the room gains.
    auto same = building;
    bath.properties.erase(kRoomTemperature);
    same.UpdateElement(bath);
    const auto before = HeatLossOf(same, envelopes.value, {});
    EXPECT_NEAR(before[0].walls - heat[0].walls, 4.0 * 10.0 * between->patches[0].u, 1e-6);
}

TEST(Energy, GroundFloorsFollowIso13370) {
    // By hand: 10 x 10 m, B' = 5 m, dt = 0.3 + 2 x 0.21 = 0.72 m, U = 4 / (15.708 + 0.72) x ln(15.708 / 0.72 + 1) = 0.7615
    EXPECT_NEAR(GroundFloorU(100.0, 40.0, 0.3, 0.0), 0.7615, 1e-4);
    // Well insulated, dt = 0.3 + 2 x 5.21 = 10.72 m: U = 2 / (0.457 x 5 + 10.72) = 0.15379
    EXPECT_NEAR(GroundFloorU(100.0, 40.0, 0.3, 5.0), 0.15379, 1e-5);
}

TEST(Energy, DaylightAgreesWithTheSumOverTheWindow) {
    auto building = Box(1);
    auto window = *building.FindElement("WINDOW");
    window.properties[kLightTransmission] = "1";
    building.UpdateElement(window);
    const auto envelopes = EnvelopesOf(building);
    ASSERT_TRUE(envelopes);
    const auto light = DaylightOf(building, envelopes.value);
    ASSERT_EQ(light.size(), 1U);
    // From the middle of the room at (2.5, 2, 0.85), the outer edge of the opening counts: 2 x 1.5 m, 2.3 m away.
    double direct = 0.0;
    constexpr int kParts = 200;
    for (int i = 0; i < kParts; ++i) {
        for (int k = 0; k < kParts; ++k) {
            const double x = -1.0 + (i + 0.5) * 2.0 / kParts;
            const double z = (k + 0.5) * 1.5 / kParts;
            const double far = std::sqrt(x * x + 2.3 * 2.3 + z * z);
            const double rise = z / far;
            direct += (1.0 + 2.0 * rise) / 3.0 * rise * (2.3 / far) / (far * far) * (2.0 / kParts) * (1.5 / kParts);
        }
    }
    direct *= 9.0 / (7.0 * std::numbers::pi); // Of the whole sky
    const double glass = 3.0;
    const double indirect = 0.01 * glass / (85.0 * 0.5) * (39.0 * 0.35 + 5.0 * 0.65);
    EXPECT_NEAR(light[0].daylight, 100.0 * (direct + indirect), 0.25);
    EXPECT_GT(light[0].average, light[0].least);
    const auto dark = Box(1, false);
    EXPECT_EQ(DaylightOf(dark, EnvelopesOf(dark).value)[0].daylight, 0.0);
}

TEST(Energy, TheSunShinesThroughSouthernWindows) {
    auto building = Box(1);
    const SitePlace place{50.0, 0.0, 0.0};
    const SunMoment day{2027, 3, 21, 12.0, 0.0};
    const auto envelopes = EnvelopesOf(building);
    ASSERT_TRUE(envelopes);
    const auto sun = SunIntoRooms(building, envelopes.value, place, day);
    ASSERT_EQ(sun.size(), 1U);
    // At noon the sun stands 40 degrees high: 1353 x 0.7^(1.554^0.678) = 836 W/m2, and cos 40 of it goes through 3 m2 with g = 0.5.
    EXPECT_NEAR(sun[0].Most(), 1.5 * (836.0 * 0.766 + 42.0 + 62.0), 130.0);
    EXPECT_EQ(sun[0].watts[2], 0.0);
    // The window looks north when the plan is turned around.
    const auto north = SunIntoRooms(building, envelopes.value, {50.0, 0.0, 180.0}, day);
    EXPECT_LT(north[0].Most(), 0.3 * sun[0].Most());
    // A long balcony above throws its shadow on it.
    IfcElement balcony{"BALCONY", "Balcony", IfcElementType::Slab, IfcDiscipline::Architecture, "LVL_1", "", "Concrete", "", BimPhase::NewConstruction, {{-3, -4, 2.5}, {8, -kWall, 2.7}}, {}};
    building.AddElement(balcony);
    EXPECT_LT(SunIntoRooms(building, envelopes.value, place, day)[0].Most(), 0.3 * sun[0].Most());
}

TEST(Energy, GbXmlHasOneSurfaceBetweenTwoRooms) {
    auto building = Box(2);
    building.SetSite(SitePlace{52.5, 13.4, 0.0});
    const std::string text = GbXmlWriter::Text(building, EnvelopesOf(building).value);
    const auto count = [&](const std::string& word) {
        std::size_t out = 0;
        for (auto at = text.find(word); at != std::string::npos; at = text.find(word, at + 1)) {
            ++out;
        }
        return out;
    };
    EXPECT_EQ(count("<Space id="), 2U);
    EXPECT_EQ(count("<Surface id="), 11U); // 2 x 6, and the wall between them counts once.
    EXPECT_EQ(count("surfaceType=\"InteriorWall\""), 1U);
    EXPECT_EQ(count("surfaceType=\"SlabOnGrade\""), 2U);
    EXPECT_EQ(count("<Opening id="), 1U);
    EXPECT_NE(text.find("<Latitude>52.5</Latitude>"), std::string::npos);
    if (const char* folder = std::getenv("SPARK3D_GBXML")) {
        std::ofstream(std::string(folder) + "/two-rooms.xml") << text;
    }
}

TEST(Energy, FloorsAreDividedWhereTheRoomsBelowEnd) {
    auto building = Box(2);
    ASSERT_TRUE(building.RemoveElement("ROOF"));
    IfcLevel upper{"LVL_2", "Upper", 2.7};
    building.AddLevel(upper);
    IfcElement slab{"SLAB", "Slab", IfcElementType::Slab, IfcDiscipline::Architecture, "LVL_2", "", "Concrete", "", BimPhase::NewConstruction, {{-kWall, -kWall, 2.5}, {10.6, 4.3, 2.7}}, {}};
    building.AddElement(slab);
    ASSERT_TRUE(BimAuthoring::AddRoomSpace(building, "ROOM_3", "Attic", "LVL_2", 0, 0, 10.3, 4, 2.5, 1));
    const auto envelopes = EnvelopesOf(building);
    ASSERT_TRUE(envelopes);
    double below = 0.0;
    for (const auto& face : envelopes.value.rooms[2].faces) {
        below += face.side == EnvelopeFace::Side::Floor && face.behind == Behind::Room ? face.area : 0.0;
    }
    EXPECT_NEAR(below, 41.2, 1e-6);
    const std::string text = GbXmlWriter::Text(building, envelopes.value);
    std::size_t ceilings = 0;
    for (auto at = text.find("\"Ceiling\""); at != std::string::npos; at = text.find("\"Ceiling\"", at + 1)) {
        ++ceilings;
    }
    EXPECT_EQ(ceilings, 2U);
    if (const char* folder = std::getenv("SPARK3D_GBXML")) {
        std::ofstream(std::string(folder) + "/two-levels.xml") << text;
    }
}

TEST(Energy, ARoomWithoutAWallOnOneSideIsNamed) {
    auto building = Box(1);
    const auto isNamed = [](const IfcDocument& one) {
        const auto notes = EnvelopesOf(one).value.notes;
        return std::any_of(notes.begin(), notes.end(), [](const auto& note) { return note.find("Open to the outside") == 0 && note.find("Room 1") != std::string::npos; });
    };
    EXPECT_FALSE(isNamed(building));
    building.RemoveElement("E");
    EXPECT_TRUE(isNamed(building));
}
