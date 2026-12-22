#include "desktop_test_fixture.hpp"
#include "device_program.hpp"
#include "kicad_test_board.hpp"

#include "spark3d/document/document_file.hpp"
#include "spark3d/electronics/kicad.hpp"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTabWidget>
#include <QTableWidget>
#include <QTextBrowser>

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

#ifdef SPARK3D_CIRCUIT_PROGRAM
TEST_F(DesktopElectronicsTest, CircuitIsSimulatedAndItsSetupIsSaved) {
    workspace.SetCircuitProgram(SPARK3D_CIRCUIT_PROGRAM);
    const QString path = DeviceFile(TestDevice());
    ASSERT_TRUE(workspace.OpenFile(path)) << Error();
    ClickAndUse(QStringLiteral("simulateCircuitButton"), [](QDialog& dialog) {
        const auto button = [&dialog](const char* name) { return dialog.findChild<QPushButton*>(QString::fromLatin1(name)); };
        const auto* message = dialog.findChild<QLabel*>(QStringLiteral("circuitMessage"));
        auto* ground = dialog.findChild<QComboBox*>(QStringLiteral("circuitGround"));
        EXPECT_EQ(ground->currentText(), QStringLiteral("GND"));
        ground->setCurrentIndex(-1);
        button("startCircuit")->click();
        EXPECT_TRUE(message->text().contains(QStringLiteral("ground"))) << message->text().toStdString();
        ground->setCurrentText(QStringLiteral("GND"));

        auto* supplies = dialog.findChild<QTableWidget*>(QStringLiteral("circuitSupplies"));
        EXPECT_EQ(supplies->rowCount(), 0); // OUT is not the name of a supply
        button("addSupply")->click();
        ASSERT_EQ(supplies->rowCount(), 1);
        qobject_cast<QComboBox*>(supplies->cellWidget(0, 0))->setCurrentText(QStringLiteral("OUT"));
        button("startCircuit")->click();
        QElapsedTimer waited;
        for (waited.start(); !button("startCircuit")->isEnabled() && waited.elapsed() < 30000;) {
            QApplication::processEvents(QEventLoop::AllEvents, 20);
        }
        EXPECT_TRUE(message->text().startsWith(QStringLiteral("Done"))) << message->text().toStdString();
        const auto* nets = dialog.findChild<QListWidget*>(QStringLiteral("circuitNets"));
        ASSERT_EQ(nets->count(), 1);
        EXPECT_EQ(nets->item(0)->checkState(), Qt::Checked);
        const auto* parts = dialog.findChild<QTreeWidget*>(QStringLiteral("circuitParts"));
        ASSERT_EQ(parts->topLevelItemCount(), 2); // R1 and the supply
        EXPECT_EQ(parts->topLevelItem(0)->text(0), QStringLiteral("R1"));
        EXPECT_TRUE(parts->topLevelItem(0)->text(2).startsWith(QLocale().toString(5))) << parts->topLevelItem(0)->text(2).toStdString();
        dialog.grab();
        dialog.reject();
    });
    EXPECT_TRUE(workspace.IsModified());
    Run("file.save");
    EXPECT_FALSE(workspace.IsModified());
    Run("file.new");
    ASSERT_TRUE(workspace.OpenFile(path)) << Error();
    ClickAndUse(QStringLiteral("simulateCircuitButton"), [](QDialog& dialog) {
        EXPECT_EQ(dialog.findChild<QTableWidget*>(QStringLiteral("circuitSupplies"))->rowCount(), 1);
        dialog.reject();
    });
    EXPECT_FALSE(workspace.IsModified());
}

TEST_F(DesktopElectronicsTest, ProgramOfAMicrocontrollerRunsAndIsSaved) {
    workspace.SetCircuitProgram(SPARK3D_CIRCUIT_PROGRAM);
    spark3d::electronics::Device device;
    device.name = "Controller";
    const auto part = [&device](std::string reference, std::string value, std::vector<spark3d::electronics::Pin> pins) {
        auto& component = device.components.emplace_back();
        component.reference = std::move(reference);
        component.value = std::move(value);
        component.pins = std::move(pins);
    };
    part("U1", "ATmega328P-PU", {{"7", "VCC", "VCC", {}}, {"8", "GND", "GND", {}}, {"19", "PB5", "LED", {}}});
    part("R1", "1k", {{"1", "", "LED", {}}, {"2", "", "GND", {}}});
    const QString path = DeviceFile(Serialize(device));

    const auto write = [this](const char* name, const QByteArray& text) {
        const QString file = folder.filePath(QString::fromLatin1(name));
        QFile out(file);
        EXPECT_TRUE(out.open(QIODevice::WriteOnly));
        out.write(text);
        return file;
    };
    const QString wrong = write("notes.hex", "This is no program");
    // Sends "ready" and switches PB5 every millisecond. See data/device_program.c.
    const QString program = write("device_program.hex", kDeviceProgram);

    ASSERT_TRUE(workspace.OpenFile(path)) << Error();
    ClickAndUse(QStringLiteral("simulateCircuitButton"), [&](QDialog& dialog) {
        const auto* message = dialog.findChild<QLabel*>(QStringLiteral("circuitMessage"));
        auto* programs = dialog.findChild<QTableWidget*>(QStringLiteral("circuitPrograms"));
        ASSERT_NE(programs, nullptr);
        ASSERT_EQ(programs->rowCount(), 1);
        const auto load = [&dialog](const QString& file) {
            bool done = false;
            QMetaObject::invokeMethod(&dialog, "LoadProgram", Q_RETURN_ARG(bool, done), Q_ARG(QString, QStringLiteral("U1")), Q_ARG(QString, file));
            return done;
        };
        EXPECT_FALSE(load(wrong));
        EXPECT_TRUE(message->text().contains(QStringLiteral(".hex"))) << message->text().toStdString();
        EXPECT_TRUE(load(program));
        EXPECT_EQ(qobject_cast<QPushButton*>(programs->cellWidget(0, 1))->text(), QStringLiteral("device_program.hex"));
        qobject_cast<QDoubleSpinBox*>(programs->cellWidget(0, 2))->setValue(16.0);

        auto* start = dialog.findChild<QPushButton*>(QStringLiteral("startCircuit"));
        start->click();
        QElapsedTimer waited;
        for (waited.start(); !start->isEnabled() && waited.elapsed() < 30000;) {
            QApplication::processEvents(QEventLoop::AllEvents, 20);
        }
        EXPECT_TRUE(message->text().startsWith(QStringLiteral("Done"))) << message->text().toStdString();
        EXPECT_TRUE(dialog.findChild<QPlainTextEdit*>(QStringLiteral("circuitSerial"))->toPlainText().startsWith(QStringLiteral("ready")));
        dialog.reject();
    });
    Run("file.save");
    Run("file.new");
    ASSERT_TRUE(workspace.OpenFile(path)) << Error();
    ClickAndUse(QStringLiteral("simulateCircuitButton"), [](QDialog& dialog) {
        auto* programs = dialog.findChild<QTableWidget*>(QStringLiteral("circuitPrograms"));
        EXPECT_EQ(qobject_cast<QPushButton*>(programs->cellWidget(0, 1))->text(), QStringLiteral("device_program.hex"));
        EXPECT_DOUBLE_EQ(qobject_cast<QDoubleSpinBox*>(programs->cellWidget(0, 2))->value(), 16.0);
        dialog.reject();
    });
    EXPECT_FALSE(workspace.IsModified());
}
#endif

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
