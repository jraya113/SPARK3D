#include "sample_house.hpp"
#include "spark3d/bim/building_text.hpp"
#include "spark3d/bim/element_shape.hpp"
#include "spark3d/bim/part_pieces.hpp"
#include "spark3d/bim/picture_places.hpp"
#include "spark3d/bim/roofs.hpp"
#include "spark3d/bim/scene_model.hpp"
#include "spark3d/bim/sun_position.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>

using namespace spark3d::bim;

namespace {

double VolumeOf(const ElementMesh& mesh) {
    IfcElement part;
    SetShape(part, mesh);
    return SolidVolume(part);
}

const PartPiece* PieceWith(const std::vector<PartPiece>& pieces, PieceUse use) {
    const auto found = std::find_if(pieces.begin(), pieces.end(), [use](const PartPiece& each) { return each.use == use; });
    return found == pieces.end() ? nullptr : &*found;
}

Aabb3 BoundsOf(const ElementMesh& mesh) {
    IfcElement part;
    SetShape(part, mesh);
    return part.bounds;
}

std::vector<PartPiece> PiecesIn(const IfcDocument& house, const char* id) {
    const auto part = house.FindElement(id);
    EXPECT_TRUE(part);
    const auto type = house.FindFamilyType(part->familyTypeId);
    return PiecesOf(*part, type ? &*type : nullptr, {});
}

} // namespace

TEST(BuildingPictures, AWindowHasAFrameAndPanes) {
    const auto house = SampleHouse();
    const auto pieces = PiecesIn(house, "WINDOW_1"); // 2.0 by 1.2 m
    const auto* frame = PieceWith(pieces, PieceUse::Frame);
    const auto* glass = PieceWith(pieces, PieceUse::Glass);
    ASSERT_TRUE(frame && glass);
    // Two panes between three posts of 60 mm
    EXPECT_NEAR(VolumeOf(glass->mesh), (2.0 - 3 * 0.06) * (1.2 - 0.12) * 0.024, 1e-6);
    EXPECT_NEAR(VolumeOf(frame->mesh), (2 * 2.0 * 0.06 + 3 * 0.06 * 1.08) * 0.07, 1e-6);
    const auto whole = house.FindElement("WINDOW_1")->bounds;
    const auto box = BoundsOf(frame->mesh);
    EXPECT_NEAR(box.SizeX(), whole.SizeX(), 1e-9);
    EXPECT_NEAR(box.SizeZ(), whole.SizeZ(), 1e-9);
    EXPECT_NEAR(box.Center().y, whole.Center().y, 1e-9); // In the middle of the wall
}

TEST(BuildingPictures, ADoorHasALeafAndHandles) {
    auto house = SampleHouse();
    auto door = *house.FindElement("DOOR_1");
    door.materialName = "Oak";
    const auto pieces = PiecesOf(door, nullptr, {});
    EXPECT_TRUE(PieceWith(pieces, PieceUse::Frame));
    EXPECT_TRUE(PieceWith(pieces, PieceUse::Leaf));
    EXPECT_TRUE(PieceWith(pieces, PieceUse::Handle));
    EXPECT_FALSE(PieceWith(pieces, PieceUse::Glass));
    door.materialName = "Aluminum / Glass";
    EXPECT_TRUE(PieceWith(PiecesOf(door, nullptr, {}), PieceUse::Glass));
}

TEST(BuildingPictures, TheSidesOfAWallShowItsOuterLayers) {
    const auto house = SampleHouse();
    const auto pieces = PiecesIn(house, "WALL_11"); // Goes along X, so its left side, with the plaster, is inside
    ASSERT_EQ(pieces.size(), 2U);
    EXPECT_EQ(pieces[0].material, "Gypsum Plaster");
    EXPECT_EQ(pieces[1].material, "Mineral Wool");
    for (const auto& p : pieces[0].mesh.points) {
        EXPECT_NEAR(p.y, 0.15, 1e-6);
    }
    std::size_t triangles = 0;
    for (const auto& piece : pieces) {
        triangles += piece.mesh.triangles.size();
    }
    EXPECT_EQ(triangles, ShapeOf(*house.FindElement("WALL_11")).triangles.size());
}

TEST(BuildingPictures, PanesAreFoundInAWindowFromAnotherProgram) {
    const auto house = SampleHouse();
    ElementMesh together;
    for (const auto& piece : PiecesIn(house, "WINDOW_1")) {
        const auto first = static_cast<std::uint32_t>(together.points.size());
        together.points.insert(together.points.end(), piece.mesh.points.begin(), piece.mesh.points.end());
        for (const auto& t : piece.mesh.triangles) {
            together.triangles.push_back({t[0] + first, t[1] + first, t[2] + first});
        }
    }
    IfcElement window;
    window.type = IfcElementType::Window;
    SetShape(window, together);
    const auto pieces = PiecesOf(window, nullptr, {});
    const auto* glass = PieceWith(pieces, PieceUse::Glass);
    const auto* frame = PieceWith(pieces, PieceUse::Frame);
    ASSERT_TRUE(glass && frame);
    EXPECT_EQ(glass->mesh.triangles.size(), 24U); // Two boxes
    EXPECT_EQ(frame->mesh.triangles.size(), 60U);

    // A color that lets light through says it, too.
    auto colored = *window.shape;
    colored.colors = {{0, {200, 200, 200, 255}}, {60, {100, 150, 200, 80}}};
    window.shape = std::make_shared<const ElementMesh>(colored);
    const auto byColor = PiecesOf(window, nullptr, {});
    ASSERT_EQ(byColor.size(), 2U);
    EXPECT_EQ(byColor[0].use, PieceUse::Frame);
    EXPECT_EQ(byColor[1].use, PieceUse::Glass);
    EXPECT_EQ(byColor[1].mesh.triangles.size(), 24U);
}

TEST(BuildingPictures, TheCameraStandsInTheRoomAndBeforeTheHouse) {
    const auto house = SampleHouse();
    const auto places = EyePlacesOf(house);
    ASSERT_EQ(places.size(), 6U);
    EXPECT_EQ(places[0].from, EyePlace::From::MinusY);
    EXPECT_LT(places[0].eye.y, -5.0);
    EXPECT_NEAR(places[0].eye.z, GroundHeightOf(house) + kEyeHeight, 1e-9);
    EXPECT_EQ(places[4].room, "Kitchen");
    const auto room = house.FindElement("ROOM_1")->bounds;
    const auto& eye = places[4].eye;
    EXPECT_GT(std::min({eye.x - room.min.x, room.max.x - eye.x, eye.y - room.min.y, room.max.y - eye.y}), 0.3);
    EXPECT_NEAR(eye.z, room.min.z + kEyeHeight, 1e-9);
    EXPECT_GT(std::hypot(places[4].target.x - eye.x, places[4].target.y - eye.y), 1.0);
}

TEST(BuildingPictures, TheGroundIsBelowTheEntranceAndNotBelowTheCellar) {
    auto house = SampleHouse();
    EXPECT_NEAR(GroundHeightOf(house), -0.15, 1e-9);
    house.AddLevel({"CELLAR", "Cellar", -2.8});
    ASSERT_TRUE(BimAuthoring::AddSlab(house, "DEEP", "Floor", "CELLAR", 0, 0, 10, 6, 0.2, "Concrete"));
    EXPECT_NEAR(GroundHeightOf(house), -0.15, 1e-9);
    EXPECT_NEAR(GroundHeightOf(IfcDocument("Empty")), -0.15, 1e-9);
}

TEST(BuildingPictures, TheSunStandsWhereTheTablesSay) {
    // The example of the NREL solar position algorithm: Golden, Colorado, zenith 50.112 and azimuth 194.340
    const SitePlace golden{39.742476, -105.1786, 0.0};
    const auto sun = SunAt(golden, {2003, 10, 17, 12.0 + 30.5 / 60.0, -7.0});
    EXPECT_NEAR(sun.height, 90.0 - 50.112, 0.02);
    EXPECT_NEAR(sun.azimuth, 194.340, 0.02);
    // On the longest day the sun at noon is 23.44 degrees higher than on the average one.
    const auto noon = SunAt({51.48, 0.0, 0.0}, {2027, 6, 21, 12.03, 0.0});
    EXPECT_NEAR(noon.height, 90.0 - 51.48 + 23.44, 0.03);
    EXPECT_NEAR(noon.azimuth, 180.0, 0.5);
    EXPECT_LT(SunAt({51.48, 0.0, 0.0}, {2027, 6, 21, 0.0, 0.0}).height, 0.0);
    // North of the building is 30 degrees clockwise from its Y axis.
    EXPECT_NEAR(SunFromY({0.0, 0.0, 30.0}, {10.0, 350.0}), 20.0, 1e-9);
}

TEST(BuildingPictures, TheFileKeepsThePlaceOfTheBuilding) {
    auto house = SampleHouse();
    EXPECT_FALSE(IfcDocument::ParseIfc4(house.SerializeIfc4().value).value.Site());
    house.SetSite(SitePlace{-33.856784, 151.215297, 12.5});
    BuildingText text;
    const auto read = IfcDocument::ParseIfc4(text.Write(house));
    ASSERT_TRUE(read) << read.error;
    ASSERT_TRUE(read.value.Site());
    EXPECT_NEAR(read.value.Site()->latitude, -33.856784, 1e-7);
    EXPECT_NEAR(read.value.Site()->longitude, 151.215297, 1e-7);
    EXPECT_NEAR(read.value.Site()->north, 12.5, 1e-6);
}

TEST(BuildingPictures, TheRoofOfTheExampleHouseHasACeiling) {
    const auto saved = BimViewerSession::BuildGableHouseTemplate().SerializeIfc4();
    ASSERT_TRUE(saved) << saved.error;
    const auto house = IfcDocument::ParseIfc4(saved.value);
    ASSERT_TRUE(house) << house.error;
    for (const auto& building : {BimViewerSession::BuildGableHouseTemplate(), house.value}) {
        const auto roof = std::find_if(building.Elements().begin(), building.Elements().end(), [](const auto& part) { return part.type == IfcElementType::Roof; });
        ASSERT_NE(roof, building.Elements().end());
        const auto type = building.FindFamilyType(roof->familyTypeId);
        const auto pieces = PiecesOf(*roof, type ? &*type : nullptr, {});
        ASSERT_EQ(pieces.size(), 2U);
        EXPECT_EQ(pieces[0].material, "Wood Truss + Shingle");
        EXPECT_EQ(pieces[0].mesh.triangles.size(), 6U) << "both slopes and both upright ends";
        EXPECT_EQ(pieces[1].material, "Gypsum Plaster");
        EXPECT_EQ(pieces[1].mesh.triangles.size(), 2U);
    }
}

TEST(BuildingPictures, TheTilesOfASlopedRoofAreOnlyOutside) {
    auto building = EmptyBuilding("House", 1, 3.0);
    SlopedRoof roof;
    roof.outline = {{0, 0, 3}, {8, 0, 3}, {8, 6, 3}, {0, 6, 3}};
    roof.slopes = SlopesFor(roof.outline, RoofKind::Gable, 35.0);
    const auto made = AddSlopedRoof(building, "ROOF", "Roof", building.Levels().front().globalId, roof, "Clay Tiles");
    ASSERT_TRUE(made) << made.error;
    UpdateShapes(building);
    const auto pieces = PiecesOf(*building.FindElement("ROOF"), nullptr, {});
    ASSERT_EQ(pieces.size(), 2U);
    EXPECT_EQ(pieces[0].material, "Clay Tiles");
    EXPECT_EQ(pieces[1].material, "Gypsum Plaster");
}
