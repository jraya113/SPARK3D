// Corrections after the first tries by hand: walls are open at their doors, ducts have names, and the sheets can be read.
#include "spark3d/bim/authoring.hpp"
#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/element_shape.hpp"
#include "spark3d/bim/scene_model.hpp"
#include "spark3d/bim/sheet_composer.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace spark3d::bim {
namespace {

double SignedVolume(const ElementMesh& mesh) {
    double six = 0.0;
    for (const auto& t : mesh.triangles) {
        const Vec3& a = mesh.points[t[0]];
        const Vec3& b = mesh.points[t[1]];
        const Vec3& c = mesh.points[t[2]];
        six += a.x * (b.y * c.z - b.z * c.y) + a.y * (b.z * c.x - b.x * c.z) + a.z * (b.x * c.y - b.y * c.x);
    }
    return six / 6.0;
}

std::size_t Count(const std::string& text, const std::string& part) {
    std::size_t count = 0;
    for (auto at = text.find(part); at != std::string::npos; at = text.find(part, at + part.size())) {
        ++count;
    }
    return count;
}

TEST(BimCorrections, AWallHasHolesWhereItsOpeningsAre) {
    const Aabb3 alongX{{1, 2, 0}, {6, 2.2, 3}};
    const std::vector<Aabb3> inX{{{2, 2, 0}, {3, 2.2, 2.1}}, {{4, 2, 0.9}, {5, 2.2, 2.1}}};
    EXPECT_NEAR(SignedVolume(BoxWithOpenings(alongX, inX)), (15.0 - 2.1 - 1.2) * 0.2, 1e-9);
    const Aabb3 alongY{{2, 1, 0}, {2.2, 6, 3}};
    const std::vector<Aabb3> inY{{{2, 2, 0}, {2.2, 3, 2.1}}};
    EXPECT_NEAR(SignedVolume(BoxWithOpenings(alongY, inY)), (15.0 - 2.1) * 0.2, 1e-9) << "the faces look outward";
    EXPECT_NEAR(SignedVolume(BoxWithOpenings(alongX, {{{10, 2, 0}, {11, 2.2, 2}}})), 3.0, 1e-9) << "beside the wall";
    EXPECT_TRUE(BoxWithOpenings(alongX, {alongX}).triangles.empty());
}

TEST(BimCorrections, NoFaceOfAWallLiesBehindItsDoor) {
    const auto doc = BimViewerSession::BuildDemoOfficeBuilding();
    const auto door = doc.FindElement("DOOR_1");
    ASSERT_TRUE(door);
    const auto scene = BimViewerSession(doc).BuildRenderScene();
    const auto wall = std::find_if(scene.nodes.begin(), scene.nodes.end(), [](const auto& each) { return each.globalId == "WALL_S"; });
    ASSERT_NE(wall, scene.nodes.end());
    const auto& box = door->bounds;
    for (std::size_t i = 0; i + 2 < wall->indices.size(); i += 3) {
        Vec3 middle{};
        for (std::size_t k = 0; k < 3; ++k) {
            const auto& p = wall->vertices[wall->indices[i + k]].position;
            middle = {middle.x + p.x / 3.0, middle.y + p.y / 3.0, middle.z + p.z / 3.0};
        }
        EXPECT_FALSE(middle.x > box.min.x + 1e-6 && middle.x < box.max.x - 1e-6 && middle.z > box.min.z + 1e-6 && middle.z < box.max.z - 1e-6);
    }
}

TEST(BimCorrections, DuctsAreNamedLikeOtherParts) {
    auto doc = EmptyBuilding("House", 1, 3.0);
    const std::vector<Vec3> straight{{0, 0, 2}, {5, 0, 2}};
    ASSERT_TRUE(BimAuthoring::AddMepRun(doc, "DUCT_1", "LVL_1", IfcElementType::Duct, straight));
    ASSERT_TRUE(BimAuthoring::AddMepRun(doc, "DUCT_2", "LVL_1", IfcElementType::Duct, straight));
    EXPECT_EQ(doc.Elements()[0].name, "Duct 1");
    EXPECT_EQ(doc.Elements()[1].name, "Duct 2");
    ASSERT_TRUE(BimAuthoring::AddMepRun(doc, "P", "LVL_1", IfcElementType::Pipe, straight, 0.1, 0.1, "Copper", "Cold water"));
    EXPECT_EQ(doc.Elements().back().name, "Cold water");
    ASSERT_TRUE(BimAuthoring::AddMepRun(doc, "Q", "LVL_1", IfcElementType::Pipe, {{0, 0, 2}, {5, 0, 2}, {5, 5, 2}}, 0.1, 0.1, "Copper", "Hot water"));
    EXPECT_EQ(doc.Elements().back().name, "Hot water, part 2");

    const auto plan = Drawing2DGenerator::GenerateFloorPlanSvg(doc, "LVL_1");
    ASSERT_TRUE(plan) << plan.error;
    EXPECT_EQ(Count(plan.value, ">Hot water (Copper)<"), 1U) << "one name for the whole pipe";
    EXPECT_EQ(plan.value.find("_SEG_1 ("), std::string::npos);
}

TEST(BimCorrections, NamesInAPlanKeepClearOfEachOther) {
    std::vector<TagBox> names(8, TagBox{"Duct 1 (Galvanized steel)", 400, 300, 165, 14, 400, 300});
    Drawing2DGenerator::ResolveTagCollisions(names, 60, 4.0);
    for (std::size_t i = 0; i < names.size(); ++i) {
        for (std::size_t j = i + 1; j < names.size(); ++j) {
            EXPECT_TRUE(std::abs(names[i].x - names[j].x) >= 165.0 || std::abs(names[i].y - names[j].y) >= 14.0) << i << " and " << j;
        }
    }
}

TEST(BimCorrections, TitleBlocksNameTheProjectAndShowTheDate) {
    const auto doc = BimViewerSession::BuildDemoOfficeBuilding();
    for (const auto& sheet : SheetComposer::AllSheets()) {
        const auto page = SheetComposer::ComposeByNumber(doc, sheet.number);
        ASSERT_TRUE(page) << sheet.number << page.error;
        EXPECT_EQ(page.value.find("SPARK3D-BIM"), std::string::npos) << sheet.number;
    }
    const auto page = SheetComposer::ComposeByNumber(doc, "A101").value;
    const auto date = page.find(">Date: ");
    ASSERT_NE(date, std::string::npos);
    const auto line = page.rfind("<text", date);
    const auto y = page.find(" y=\"", line) + 4;
    // The field of the sheet number starts at 1014 and would cover what lies lower.
    EXPECT_LT(std::stod(page.substr(y, page.find('"', y) - y)) + 9.5 * 0.3, 1014.0 - 1.0);
}

TEST(BimCorrections, TheElectricalSheetShowsLevelsWithRooms) {
    auto doc = BimViewerSession::BuildDemoOfficeBuilding();
    auto sheet = SheetComposer::BuildDefaultE101Sheet(doc);
    ASSERT_EQ(sheet.viewports.size(), 1U) << "Level 2 has no room";
    EXPECT_EQ(sheet.viewports[0].levelGlobalId, "LVL_1");
    ASSERT_TRUE(BimAuthoring::AddRoomSpace(doc, "ROOM_2", "Office", "LVL_2", 1, 1, 9, 9, 2.7, 4));
    sheet = SheetComposer::BuildDefaultE101Sheet(doc);
    ASSERT_EQ(sheet.viewports.size(), 2U);
    EXPECT_EQ(sheet.viewports[1].levelGlobalId, "LVL_2");
    const auto empty = SheetComposer::ComposeByNumber(EmptyBuilding("House", 2, 3.0), "E101");
    ASSERT_TRUE(empty) << empty.error;
    EXPECT_NE(empty.value.find("No rooms on this level"), std::string::npos);
}

} // namespace
} // namespace spark3d::bim
