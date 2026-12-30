#include "spark3d/bim/scene_model.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>

using namespace spark3d::bim;

TEST(BimViewerTest, DemoBuildingSceneGeneratesTrianglesAndHighlightsClashes) {
    BimViewerSession session;
    const auto scene = session.BuildRenderScene();
    EXPECT_GT(scene.nodes.size(), 10u);
    // The stair has 12 steps and 2 x 6 pieces of its side beams. The walls around the door and the window have 22 and 32 faces.
    const std::size_t faces = (scene.nodes.size() - 3u) * 6u + 144u + 22u + 32u;
    EXPECT_EQ(scene.totalTriangles, faces * 2u);
    EXPECT_EQ(scene.totalVertices, faces * 4u);
    EXPECT_EQ(scene.clashHighlightedCount, 2u); // BEAM_1 and DUCT_1

    const auto insp = session.InspectElement("DUCT_1");
    ASSERT_TRUE(insp.found);
    EXPECT_EQ(insp.ifcEntity, "IFCDUCTSEGMENT");
    EXPECT_EQ(insp.discipline, "MEP");
    ASSERT_EQ(insp.clashIds.size(), 1u);
}

TEST(BimViewerTest, SectionBoxClipsGeometryAndFiltersDisciplines) {
    BimViewerSession session;
    SectionBox3D box;
    box.enabled = true;
    box.bounds = {{0.0, 0.0, 0.0}, {12.0, 12.0, 3.4}};
    session.SetSectionBox(box);
    const auto cropped = session.BuildRenderScene();
    EXPECT_LE(cropped.bounds.max.z, 3.4 + 1e-6);

    session.ResetSectionBoxToProjectBounds();
    session.SetDisciplineVisible(IfcDiscipline::MEP, false);
    const auto noMep = session.BuildRenderScene();
    for (const auto& n : noMep.nodes) {
        EXPECT_NE(n.discipline, IfcDiscipline::MEP);
    }
    EXPECT_EQ(noMep.clashHighlightedCount, 0u);
}

TEST(BimViewerTest, WalkthroughCameraMovesAndSnapsToLevel) {
    WalkthroughCamera cam;
    cam.JumpToLevel(3.6, 1.0, 2.0);
    EXPECT_NEAR(cam.Position().z, 5.25, 1e-6);

    const double startX = cam.Position().x;
    cam.Turn(-45.0, 10.0); // yaw -> 0 deg (+X)
    cam.MoveForward(4.0);
    EXPECT_GT(cam.Position().x, startX + 3.8);
    EXPECT_GT(cam.Position().z, 5.25);

    const double startY = cam.Position().y;
    cam.StrafeRight(2.0);
    EXPECT_LT(cam.Position().y, startY - 1.9);
}

TEST(BimViewerTest, ExportsValidWavefrontObjMesh) {
    BimViewerSession session;
    const auto scene = session.BuildRenderScene();
    const auto out = std::filesystem::temp_directory_path() / "spark3d_bim_demo.obj";
    ASSERT_TRUE(BimViewerSession::ExportSceneObj(scene, out).ok);

    std::ifstream ifs(out);
    ASSERT_TRUE(ifs.is_open());
    std::string text((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    ifs.close();
    EXPECT_NE(text.find("o BEAM_1"), std::string::npos);
    EXPECT_NE(text.find("o DUCT_1"), std::string::npos);
    EXPECT_NE(text.find("\nf "), std::string::npos);
    std::filesystem::remove(out);
}

TEST(BimViewerTest, DeleteElementCascadesHostedOpeningAndUndoRedoRestores) {
    BimViewerSession session;
    const std::size_t initialCount = session.Document().Elements().size();
    ASSERT_TRUE(session.Document().FindElement("WALL_S").has_value());
    ASSERT_TRUE(session.Document().FindElement("DOOR_1").has_value());

    ASSERT_TRUE(session.DeleteElement("WALL_S"));
    EXPECT_FALSE(session.Document().FindElement("WALL_S").has_value());
    EXPECT_FALSE(session.Document().FindElement("DOOR_1").has_value()); // hosted door cascaded
    EXPECT_EQ(session.Document().Elements().size(), initialCount - 2u);
    EXPECT_TRUE(session.CanUndo());
    EXPECT_FALSE(session.CanRedo());

    ASSERT_TRUE(session.Undo());
    EXPECT_EQ(session.Document().Elements().size(), initialCount);
    EXPECT_TRUE(session.Document().FindElement("WALL_S").has_value());
    EXPECT_TRUE(session.Document().FindElement("DOOR_1").has_value());
    EXPECT_TRUE(session.CanRedo());

    ASSERT_TRUE(session.Redo());
    EXPECT_EQ(session.Document().Elements().size(), initialCount - 2u);
}

TEST(BimViewerTest, RemoveElementReturnsFalseForUnknownId) {
    BimViewerSession session;
    EXPECT_FALSE(session.DeleteElement("DOES_NOT_EXIST"));
    EXPECT_FALSE(session.CanUndo());
}
