#include "desktop_test_fixture.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"

namespace {

class DesktopComponentTest : public DesktopWorkspaceTest {
protected:
    /// Saves a block as a document of its own.
    QString SaveBlock(const char* name, double height) {
        DocumentSession part;
        FeatureNode f;
        f.type = FeatureType::Box;
        f.parameters = {{"dx", 40}, {"dy", 30}, {"dz", height}};
        EXPECT_TRUE(part.AddFeature(f).ok);
        const QString path = folder.filePath(QString::fromLatin1(name) + QStringLiteral(".spark3d"));
        EXPECT_TRUE(spark3d::document::SaveDocument(part.ExportState(), path.toStdString()).ok);
        return path;
    }

    /// Clicks Place, picks the file, and enters `values` into the panel that follows.
    void Place(const QString& file, const std::map<QString, double>& values = {}) {
        QTimer::singleShot(0, [this, file, values]() {
            auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
            ASSERT_NE(dialog, nullptr) << status;
            dialog->selectFile(file);
            WhenPanelOpens([this, values](QDialog& panel) { Accept(panel, values); });
            static_cast<QDialog*>(dialog)->accept();
        });
        Click(QStringLiteral("placeButton"));
    }

    void WhenPanelOpens(const std::function<void(QDialog&)>& use, int tries = 200) {
        QTimer::singleShot(10, [this, use, tries]() {
            auto* panel = OpenDialog();
            if (panel && panel->objectName() == QStringLiteral("commandPanel")) {
                use(*panel);
            } else if (tries > 0) {
                WhenPanelOpens(use, tries - 1);
            } else {
                ADD_FAILURE() << "no panel: " << status;
            }
        });
    }
};

TEST_F(DesktopComponentTest, PartsArePlacedFromTheirFiles) {
    const QString block = SaveBlock("block", 10);
    Place(block);
    ExpectAdded(FeatureType::Component, 1);
    Place(block, {{"y", 100}, {"turnZ", 90}});
    ExpectAdded(FeatureType::Component, 2);

    const auto features = session.ListFeatures();
    EXPECT_EQ(features[0].name, "block:1");
    EXPECT_EQ(features[1].name, "block:2");
    EXPECT_EQ(features[0].parameters.at("grounded"), 1.0);
    EXPECT_EQ(features[1].parameters.at("grounded"), 0.0);
    const auto bodies = session.ListBodies();
    EXPECT_NEAR(bodies[0].bounds.min.x, 0.0, 1e-3);
    EXPECT_NEAR(bodies[1].bounds.max.y, 140.0, 1e-3);
    EXPECT_NEAR(bodies[1].bounds.SizeX(), 30.0, 1e-3);
    ASSERT_NE(Row("block:2"), nullptr);
}

TEST_F(DesktopComponentTest, PlusPlacesTheSamePartAgain) {
    const QString block = SaveBlock("block", 10);
    QTimer::singleShot(0, [&]() {
        auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
        ASSERT_NE(dialog, nullptr);
        dialog->selectFile(block);
        WhenPanelOpens([this](QDialog& panel) {
            auto* plus = panel.findChild<QPushButton*>(QStringLiteral("repeatButton"));
            ASSERT_NE(plus, nullptr);
            WhenPanelOpens([this](QDialog& next) { Accept(next); }); // Without another file dialog
            plus->click();
        });
        static_cast<QDialog*>(dialog)->accept();
    });
    Click(QStringLiteral("placeButton"));
    for (int i = 0; i < 200 && session.ListFeatures().size() < 2; ++i) {
        QTest::qWait(10);
    }
    ASSERT_EQ(session.ListFeatures().size(), 2u) << status;
    EXPECT_GT(session.ListBodies()[1].bounds.min.x, session.ListBodies()[0].bounds.max.x);
}

TEST_F(DesktopComponentTest, ChangedPartFilesAreTakenOver) {
    Place(SaveBlock("block", 10));
    Click(QStringLiteral("updateComponentsButton"));
    EXPECT_EQ(status, "All parts are up to date.");
    QTest::qWait(20); // For another time stamp
    SaveBlock("block", 25);
    Click(QStringLiteral("updateComponentsButton"));
    EXPECT_NEAR(Volume(LastBody()), 40.0 * 30.0 * 25.0, 1e-6) << status;
}

TEST_F(DesktopComponentTest, OpeningNamesTheMissingParts) {
    const QString block = SaveBlock("block", 10);
    const QString assembly = folder.filePath(QStringLiteral("assembly.spark3d"));
    Place(block);
    PickFile(assembly);
    Run("file.save_as");
    ASSERT_TRUE(QFile::remove(block));
    ASSERT_TRUE(workspace.OpenFile(assembly));
    EXPECT_NE(Error().find("block.spark3d was not found"), std::string::npos) << Error();
    ASSERT_EQ(session.ListFeatures().size(), 1u);

    // The assembly cannot be placed in itself.
    Place(SaveBlock("block", 10));
    Run("file.save");
    PickFile(assembly);
    Click(QStringLiteral("placeButton"));
    EXPECT_NE(Error().find("cannot be placed in itself"), std::string::npos) << Error();
}

} // namespace
