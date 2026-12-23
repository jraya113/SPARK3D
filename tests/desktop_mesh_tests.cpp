// The panels of the mesh commands.
#include "desktop_test_fixture.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/meshedit/mesh_edit.hpp"

#include <QImage>
#include <QPushButton>
#include <QTemporaryDir>

namespace {

namespace meshedit = spark3d::meshedit;

class DesktopMeshTest : public DesktopWorkspaceTest {
protected:
    /// A box that has become a mesh.
    std::string AddMeshBox(double size, const Vec3& at = {}) {
        AddBox(size, size, size, at);
        Select(LastBody());
        ClickAndAccept(QStringLiteral("solidToMeshButton"));
        EXPECT_TRUE(Error().empty()) << Error();
        return LastBody();
    }
    spark3d::kernel::Triangles Mesh(const std::string& body) const {
        const auto shape = session.GetBodyShape(body);
        EXPECT_TRUE(shape.ok && spark3d::kernel::IsMesh(shape.value));
        return shape ? spark3d::kernel::TrianglesOf(shape.value) : spark3d::kernel::Triangles{};
    }
    double HighestX(const std::string& body) const {
        double high = -1.0e9;
        for (const auto& p : Mesh(body).points) {
            high = std::max(high, p.x);
        }
        return high;
    }
};

TEST_F(DesktopMeshTest, ASolidBecomesAMeshThatCanBeChanged) {
    const auto body = AddMeshBox(20);
    EXPECT_EQ(Mesh(body).corners.size(), 12U);
    ClickAndAccept(QStringLiteral("meshRemeshButton"), {{"length", 4}});
    EXPECT_TRUE(Error().empty()) << Error();
    EXPECT_GT(Mesh(body).corners.size(), 200U);
    EXPECT_TRUE(meshedit::CheckMesh(Mesh(body)).Closed());
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_EQ(Mesh(body).corners.size(), 12U) << "one step back";
}

TEST_F(DesktopMeshTest, OneMeshIsCutOutOfAnother) {
    if (!meshedit::HasMeshBooleans()) {
        GTEST_SKIP();
    }
    const auto first = AddMeshBox(20);
    AddMeshBox(20, {10, 0, 0});
    Select(first);
    ClickAndAccept(QStringLiteral("meshCombineButton"), {{"operation", 1}});
    EXPECT_TRUE(Error().empty()) << Error();
    EXPECT_NEAR(HighestX(first), 10.0, 1.0e-6);
}

TEST_F(DesktopMeshTest, ATextureAsksForItsPlace) {
    AddMeshBox(20);
    ClickAndUse(QStringLiteral("meshTextureButton"), [&](QDialog& panel) {
        EXPECT_FALSE(panel.findChild<QWidget*>(QStringLiteral("spacing"))->isHidden());
        EXPECT_TRUE(panel.findChild<QWidget*>(QStringLiteral("choosePicture"))->isHidden());
        panel.findChild<QComboBox*>(QStringLiteral("pattern"))->setCurrentIndex(0);
        EXPECT_TRUE(panel.findChild<QWidget*>(QStringLiteral("spacing"))->isHidden());
        auto* choose = panel.findChild<QPushButton*>(QStringLiteral("choosePicture"));
        EXPECT_FALSE(choose->isHidden());
        EXPECT_TRUE(panel.findChild<QWidget*>(QStringLiteral("invertPicture"))->isHidden());
        QTemporaryDir folder;
        QImage picture(40, 20, QImage::Format_RGB32);
        picture.fill(Qt::white);
        ASSERT_TRUE(picture.save(folder.filePath(QStringLiteral("logo.png"))));
        PickFile(folder.filePath(QStringLiteral("logo.png")));
        choose->click();
        EXPECT_FALSE(panel.findChild<QWidget*>(QStringLiteral("invertPicture"))->isHidden()) << "there is a picture now";
        panel.reject();
    });
    EXPECT_EQ(session.ListFeatures().size(), 2U);
}

TEST_F(DesktopMeshTest, AFormFollowsAMesh) {
    const auto mesh = AddMeshBox(20);
    Select(mesh);
    ClickAndUse(QStringLiteral("formButton"), [&](QDialog& panel) {
        const auto* type = panel.findChild<QComboBox*>(QStringLiteral("type"));
        EXPECT_EQ(type->currentIndex(), type->count() - 1) << "a selected mesh is what the form starts with";
        Accept(panel, {{"facesOfMesh", 54}});
    });
    EXPECT_TRUE(Error().empty()) << Error();
    const auto form = session.ListFeatures().back();
    ASSERT_EQ(form.type, FeatureType::Freeform);
    EXPECT_NEAR(Volume(form.outputBodyId), 8000.0, 10.0);
    EXPECT_TRUE(workspace.HiddenBodies().contains(mesh)) << "the form takes its place in the view";
}

} // namespace
