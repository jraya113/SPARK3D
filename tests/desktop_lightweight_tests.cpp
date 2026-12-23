// The panels for lattices, patterns over a face and shapes between faces.
#include "desktop_test_fixture.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/meshedit/mesh_edit.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>

namespace {

namespace param = spark3d::document::param;

class DesktopLightweightTest : public DesktopWorkspaceTest {
protected:
    std::string FaceTowards(const std::string& body, const Vec3& way) const {
        for (const auto& face : session.ListFaces(body)) {
            const auto& n = face.info.normal;
            if (n.x * way.x + n.y * way.y + n.z * way.z > 0.99) {
                return face.id;
            }
        }
        return {};
    }
};

TEST_F(DesktopLightweightTest, ALatticeShowsWhatItsChoicesNeed) {
    if (!spark3d::meshedit::HasMeshBooleans()) {
        GTEST_SKIP();
    }
    AddBox(20, 20, 20);
    const auto body = LastBody();
    ClickAndUse(QStringLiteral("latticeButton"), [&](QDialog& panel) {
        const auto hidden = [&](const char* name) { return panel.findChild<QWidget*>(QString::fromLatin1(name))->isHidden(); };
        auto* note = panel.findChild<QLabel*>(QStringLiteral("thickness"));
        EXPECT_FALSE(note->text().contains(QStringLiteral("powder")));
        EXPECT_TRUE(hidden("cellY") && hidden("nearFaces") && hidden("share2") && hidden("openFaces") && hidden("moveX"));
        panel.findChild<QComboBox*>(QStringLiteral("spread"))->setCurrentIndex(2);
        EXPECT_FALSE(hidden("nearFaces") || hidden("share2") || hidden("blend"));
        EXPECT_TRUE(hidden("axis"));
        panel.findChild<QDoubleSpinBox*>(QStringLiteral("skin"))->setValue(1.0);
        EXPECT_FALSE(hidden("openFaces"));
        EXPECT_TRUE(note->text().contains(QStringLiteral("powder"))) << "nothing lets it out";
        panel.findChild<QDoubleSpinBox*>(QStringLiteral("skin"))->setValue(0.0);
        Accept(panel, {{"spread", 0}, {"detail", 0.0}, {"share", 0.4}});
    });
    EXPECT_TRUE(Error().empty()) << Error();
    const auto made = session.ListFeatures().back();
    ASSERT_EQ(made.type, FeatureType::Lattice);
    EXPECT_FALSE(made.parameters.contains(param::kLength)) << "the cells are cubes";
    EXPECT_DOUBLE_EQ(made.parameters.at(param::kShare), 0.4);
    EXPECT_TRUE(spark3d::kernel::IsMesh(session.GetBodyShape(body).value));
}

TEST_F(DesktopLightweightTest, APatternStartsWithTheSelectedFace) {
    AddBox(30, 20, 4);
    const auto body = LastBody();
    Select(FaceTowards(body, {0, 0, 1}));
    ClickAndUse(QStringLiteral("facePatternButton"), [&](QDialog& panel) {
        const auto hidden = [&](const char* name) { return panel.findChild<QWidget*>(QString::fromLatin1(name))->isHidden(); };
        EXPECT_TRUE(panel.findChild<QLabel*>(QStringLiteral("number"))->text().contains(QLatin1Char(' ')));
        EXPECT_TRUE(hidden("spokes") && hidden("rowGap") && hidden("parallel"));
        panel.findChild<QCheckBox*>(QStringLiteral("throughAll"))->setChecked(true);
        EXPECT_TRUE(hidden("depth"));
        Accept(panel);
    });
    EXPECT_TRUE(Error().empty()) << Error();
    const auto made = session.ListFeatures().back();
    ASSERT_EQ(made.type, FeatureType::FacePattern);
    EXPECT_DOUBLE_EQ(made.parameters.at(param::kDepth), 0.0);
    EXPECT_LT(Volume(body), 2300.0);
}

TEST_F(DesktopLightweightTest, FacesOfTwoBodiesAreConnected) {
    AddBox(5, 20, 20);
    const auto left = LastBody();
    AddBox(5, 20, 20, {45, 0, 0});
    const auto right = LastBody();
    Select(FaceTowards(left, {1, 0, 0}));
    Select(FaceTowards(right, {-1, 0, 0}), true);
    ClickAndUse(QStringLiteral("connectFacesButton"), [&](QDialog& panel) {
        EXPECT_TRUE(panel.findChild<QWidget*>(QStringLiteral("clearance"))->isHidden()) << "nothing to avoid";
        Accept(panel, {{"style", 4}});
    });
    EXPECT_TRUE(Error().empty()) << Error();
    const auto made = session.ListFeatures().back();
    ASSERT_EQ(made.type, FeatureType::ConnectFaces);
    EXPECT_EQ(made.targetFaceIds.size(), 2U);
    const double block = 40.0 * 20.0 * 20.0;
    EXPECT_GT(Volume(made.outputBodyId), 0.8 * block);
    EXPECT_LT(Volume(made.outputBodyId), 1.001 * block);
}

} // namespace
