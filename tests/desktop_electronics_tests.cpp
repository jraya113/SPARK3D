#include "desktop_test_fixture.hpp"
#include "kicad_test_board.hpp"

#include "spark3d/document/document_file.hpp"
#include "spark3d/electronics/kicad.hpp"

#include <QTabWidget>

namespace {

using spark3d::electronics::ParseKicadBoard;
using spark3d::electronics::Serialize;

class DesktopElectronicsTest : public DesktopWorkspaceTest {
protected:
    /// A saved document with a body and this device text.
    QString DeviceFile(const std::string& device) {
        AddBox(40, 20, 1.2);
        auto state = session.ExportState();
        state.properties["device"] = device;
        const QString path = folder.filePath(QStringLiteral("device.spark3d"));
        const auto saved = spark3d::document::SaveDocument(state, std::filesystem::path(path.toStdU16String()));
        EXPECT_TRUE(saved) << saved.error;
        return path;
    }

    static std::string TestDevice() {
        auto read = ParseKicadBoard(TestBoard());
        EXPECT_TRUE(read) << read.error;
        read.value.device.name = "Tester";
        return Serialize(read.value.device);
    }

    static std::string DeviceIn(const QString& path) {
        const auto state = spark3d::document::LoadDocument(std::filesystem::path(path.toStdU16String()));
        EXPECT_TRUE(state) << state.error;
        const auto it = state.value.properties.find("device");
        return it == state.value.properties.end() ? std::string() : it->second;
    }
};

TEST_F(DesktopElectronicsTest, ContentsListConnectorsComponentsAndConnections) {
    ASSERT_TRUE(workspace.OpenFile(DeviceFile(TestDevice()))) << Error();
    ClickAndUse(QStringLiteral("deviceContentsButton"), [](QDialog& dialog) {
        const QString summary = dialog.findChild<QLabel*>(QStringLiteral("deviceSummary"))->text();
        EXPECT_TRUE(summary.startsWith(QStringLiteral("Tester"))) << summary.toStdString();
        const auto* connectors = dialog.findChild<QTreeWidget*>(QStringLiteral("deviceConnectors"));
        ASSERT_EQ(connectors->topLevelItemCount(), 1);
        EXPECT_EQ(connectors->topLevelItem(0)->text(0), QStringLiteral("J1"));
        ASSERT_EQ(connectors->topLevelItem(0)->childCount(), 2);
        EXPECT_EQ(connectors->topLevelItem(0)->child(1)->text(2), QStringLiteral("OUT"));
        EXPECT_EQ(dialog.findChild<QTreeWidget*>(QStringLiteral("deviceComponents"))->topLevelItemCount(), 3);
        const auto* nets = dialog.findChild<QTreeWidget*>(QStringLiteral("deviceNets"));
        ASSERT_EQ(nets->topLevelItemCount(), 2);
        EXPECT_EQ(nets->topLevelItem(0)->text(1), QStringLiteral("J1.1, R1.2"));
        dialog.reject();
    });
}

TEST_F(DesktopElectronicsTest, DeviceStaysInTheDocumentUntilAnotherIsStarted) {
    const QString path = DeviceFile(TestDevice());
    ASSERT_TRUE(workspace.OpenFile(path)) << Error();
    AddBox(5, 5, 5);
    Run("file.save");
    EXPECT_FALSE(workspace.IsModified()) << Error();
    EXPECT_EQ(DeviceIn(path), TestDevice());

    Run("file.new");
    Click(QStringLiteral("deviceContentsButton"));
    EXPECT_NE(Error().find("not an electronic device"), std::string::npos) << Error();
}

TEST_F(DesktopElectronicsTest, DamagedDeviceIsReported) {
    ASSERT_TRUE(workspace.OpenFile(DeviceFile("{\"version\": 1}")));
    EXPECT_NE(Error().find("without its connectors"), std::string::npos) << Error();
}

TEST_F(DesktopElectronicsTest, KicadBoardOpensAsADevice) {
    const QString board = folder.filePath(QStringLiteral("tester.kicad_pcb"));
    QFile file(board);
    ASSERT_TRUE(file.open(QIODevice::WriteOnly));
    file.write(QByteArray::fromStdString(TestBoard()));
    file.close();
    if (spark3d::electronics::FindKicadCli().empty()) {
        Answer(QMessageBox::Ok);
        EXPECT_FALSE(workspace.OpenFile(board));
        EXPECT_NE(Error().find("kicad.org"), std::string::npos) << Error();
        return;
    }
    ASSERT_TRUE(workspace.OpenFile(board)) << Error();
    ASSERT_EQ(session.ListBodies().size(), 1u);
    EXPECT_EQ(session.ListBodies().front().name, "Board");
    EXPECT_NE(Error().find("J1, R1"), std::string::npos) << Error();
    ClickAndUse(QStringLiteral("deviceContentsButton"), [](QDialog& dialog) { dialog.reject(); });

    AddBox(5, 5, 5, {100, 0, 0});
    PickFile(board);
    Click(QStringLiteral("importButton"));
    EXPECT_EQ(session.ListBodies().size(), 3u);
    EXPECT_NE(Error().find("Imported the shape"), std::string::npos) << Error();
}

} // namespace
