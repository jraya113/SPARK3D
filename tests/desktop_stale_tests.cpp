// Local Update and the amber tabs of documents whose parts have changed.
#include "desktop_test_fixture.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"

#include <filesystem>

namespace {

namespace fs = std::filesystem;

class DesktopStaleTest : public DesktopWorkspaceTest {
protected:
    /// Saves a box of this height as Block.SPARK, later than it was saved before.
    void SaveBlock(double height) {
        DocumentSession part;
        FeatureNode box;
        box.type = FeatureType::Box;
        box.parameters = {{"dx", 10}, {"dy", 10}, {"dz", height}};
        ASSERT_TRUE(part.AddFeature(box).ok);
        const auto saved = spark3d::document::SaveDocument(part.ExportState(), Block());
        ASSERT_TRUE(saved) << saved.error;
        fs::last_write_time(Block(), fs::last_write_time(Block()) + std::chrono::seconds(2 * ++saves));
    }
    [[nodiscard]] fs::path Block() const { return fs::path(folder.path().toStdString()) / "Block.SPARK"; }

    void PlaceBlock() {
        FeatureNode placed;
        placed.type = FeatureType::Component;
        placed.componentFile = Block().generic_string();
        placed.component = spark3d::document::ComponentLibrary().Load(placed.componentFile);
        const auto result = session.AddFeature(placed);
        ASSERT_TRUE(result.ok) << result.error;
        Run("asm.update"); // From here on, the workspace has read the part itself.
        emit workspace.DocumentMutated();
    }

    [[nodiscard]] QToolButton* Bolt() { return workspace.findChild<QToolButton*>(QStringLiteral("localUpdateButton")); }
    [[nodiscard]] bool BoltIs(bool lit) {
        return QTest::qWaitFor([&]() { return Bolt()->isEnabled() == lit; }, 5000);
    }
    [[nodiscard]] double Height() { return session.ListBodies().front().bounds.SizeZ(); }

    int saves = 0;
};

} // namespace

TEST_F(DesktopStaleTest, TheBoltLightsUpAndTakesOverTheChange) {
    SaveBlock(10);
    PlaceBlock();
    QTest::qWait(300);
    EXPECT_FALSE(Bolt()->isEnabled());

    SaveBlock(25);
    ASSERT_TRUE(BoltIs(true)) << "the change of the file was not noticed";
    EXPECT_TRUE(Bolt()->toolTip().contains(QStringLiteral("Block"))) << Bolt()->toolTip().toStdString();
    auto* tab = workspace.findChild<QToolButton*>(QStringLiteral("documentTab"));
    EXPECT_TRUE(tab->property("stale").toBool());
    EXPECT_NEAR(Height(), 10.0, 1e-6) << "nothing changes by itself";

    Bolt()->click();
    EXPECT_NEAR(Height(), 25.0, 1e-6) << status;
    EXPECT_TRUE(BoltIs(false));
    EXPECT_FALSE(tab->property("stale").toBool());
    EXPECT_FALSE(tab->toolTip().contains(QStringLiteral("Changed since")));

    Run("edit.undo");
    EXPECT_NEAR(Height(), 10.0, 1e-6) << "one step takes it back";
}

TEST_F(DesktopStaleTest, TheTabOfAnotherDocumentTurnsAmber) {
    SaveBlock(10);
    PlaceBlock();
    QTest::qWait(300);
    Run("file.new");
    auto* other = workspace.findChild<QToolButton*>(QStringLiteral("otherDocumentTab"));
    ASSERT_NE(other, nullptr);
    SaveBlock(30);
    EXPECT_TRUE(QTest::qWaitFor([&]() { return other->property("stale").toBool(); }, 5000));
    EXPECT_FALSE(Bolt()->isEnabled()) << "the shown document has no parts";
    EXPECT_TRUE(other->toolTip().contains(QStringLiteral("Block"))) << other->toolTip().toStdString();
}

TEST_F(DesktopStaleTest, WithoutChangesTheCommandSaysSo) {
    Run("doc.local_update");
    EXPECT_NE(status.find("up to date"), std::string::npos) << status;
}
