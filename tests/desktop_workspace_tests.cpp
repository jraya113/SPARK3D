#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <gtest/gtest.h>

#include <QApplication>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QTimer>
#include <QToolButton>

#include <map>
#include <numbers>

namespace {

using spark3d::document::DocumentSession;
using spark3d::ui::desktop::DesktopWorkspace;

class DesktopWorkspaceTest : public ::testing::Test {
protected:
    /// Clicks a ribbon button, types `values` into the dialog it opens and accepts it.
    void ClickAndAccept(const QString& buttonName, const std::map<QString, double>& values) {
        auto* button = workspace.findChild<QToolButton*>(buttonName);
        ASSERT_NE(button, nullptr) << buttonName.toStdString();
        bool sawDialog = false;
        QTimer::singleShot(0, [&]() {
            auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (!dialog) {
                return;
            }
            sawDialog = true;
            for (const auto& [name, value] : values) {
                auto* spin = dialog->findChild<QDoubleSpinBox*>(name);
                EXPECT_NE(spin, nullptr) << name.toStdString();
                if (spin) {
                    spin->setValue(value);
                }
            }
            dialog->accept();
        });
        button->click();
        EXPECT_TRUE(sawDialog);
    }

    DocumentSession session;
    DesktopWorkspace workspace{session};
};

TEST_F(DesktopWorkspaceTest, StressFieldIsDisabledWhileThereAreNoSolverResults) {
    const auto* button = workspace.findChild<QToolButton*>(QStringLiteral("stressFieldButton"));
    ASSERT_NE(button, nullptr);
    EXPECT_FALSE(button->isEnabled());
    EXPECT_FALSE(button->toolTip().isEmpty());
}

TEST_F(DesktopWorkspaceTest, RevolveUsesTheAngleTheUserTypes) {
    ClickAndAccept(QStringLiteral("revolveButton"), {{"width", 10.0}, {"height", 20.0}, {"angle", 90.0}});

    const auto features = session.ListFeatures();
    ASSERT_EQ(features.size(), 1u);
    const auto volume = session.GetBodyVolume(features.front().outputBodyId);
    ASSERT_TRUE(volume.ok) << volume.error;
    EXPECT_NEAR(volume.value, std::numbers::pi * 100.0 * 20.0 / 4.0, 1.0e-3);
}

TEST_F(DesktopWorkspaceTest, LoftUsesTheRadiiTheUserTypes) {
    ClickAndAccept(
        QStringLiteral("loftButton"), {{"radiusBottom", 30.0}, {"radiusTop", 15.0}, {"height", 40.0}});

    const auto features = session.ListFeatures();
    ASSERT_EQ(features.size(), 1u);
    const auto volume = session.GetBodyVolume(features.front().outputBodyId);
    ASSERT_TRUE(volume.ok) << volume.error;
    const double expected =
        std::numbers::pi * 40.0 / 3.0 * (30.0 * 30.0 + 30.0 * 15.0 + 15.0 * 15.0);
    EXPECT_NEAR(volume.value, expected, expected * 1.0e-3);
}

TEST_F(DesktopWorkspaceTest, RibbonFeaturesOnlyUseParameterNamesTheDocumentReads) {
    ClickAndAccept(QStringLiteral("revolveButton"), {});
    ClickAndAccept(QStringLiteral("loftButton"), {});

    ASSERT_EQ(session.ListFeatures().size(), 2u);
    for (const auto& feature : session.ListFeatures()) {
        for (const auto& [name, value] : feature.parameters) {
            EXPECT_TRUE(spark3d::document::IsKnownParameter(feature.type, name))
                << feature.name << " sends '" << name << "'";
        }
    }
}

} // namespace

int main(int argc, char** argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QApplication app(argc, argv);
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
