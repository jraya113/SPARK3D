#include "desktop_test_fixture.hpp"
#include "device_program.hpp"
#include "kicad_test_board.hpp"
#include "sketch_model_fixture.hpp"

#include "spark3d/document/component.hpp"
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

    /// A device with one plug, J1, that has these connections, and the components given.
    static spark3d::electronics::Device Plug(const std::vector<std::string>& nets, std::vector<spark3d::electronics::Component> others = {}) {
        spark3d::electronics::Device device;
        device.components = std::move(others);
        auto& plug = device.components.emplace_back();
        plug.reference = "J1";
        plug.isConnector = true;
        for (const auto& net : nets) {
            plug.pins.push_back({std::to_string(plug.pins.size() + 1), "", net, {}});
        }
        return device;
    }

    /// Saves a device in a file of its own and places it in the assembly.
    void Place(const std::string& name, const spark3d::electronics::Device& device, double x) {
        DocumentSession part;
        FeatureNode box;
        box.type = FeatureType::Box;
        box.parameters = {{"dx", 40}, {"dy", 20}, {"dz", 1.2}};
        ASSERT_TRUE(part.AddFeature(box).ok);
        auto state = part.ExportState();
        state.properties["device"] = Serialize(device);
        const std::filesystem::path path(folder.filePath(QString::fromStdString(name) + QStringLiteral(".spark3d")).toStdU16String());
        const auto saved = spark3d::document::SaveDocument(state, path);
        ASSERT_TRUE(saved) << saved.error;
        FeatureNode f;
        f.type = FeatureType::Component;
        f.name = name + ":1";
        f.componentFile = spark3d::document::ComponentFileName(path);
        f.component = library.Load(f.componentFile);
        f.plane.origin = {x, 0, 0};
        const auto placed = session.AddFeature(f);
        ASSERT_TRUE(placed.ok) << placed.error;
        workspace.RefreshFromDocument();
    }

    /// Saves the assembly as it is now and opens it, so that Save knows its file.
    QString OpenAssembly() {
        const QString path = folder.filePath(QStringLiteral("assembly.spark3d"));
        const auto saved = spark3d::document::SaveDocument(session.ExportState(), std::filesystem::path(path.toStdU16String()));
        EXPECT_TRUE(saved) << saved.error;
        EXPECT_TRUE(workspace.OpenFile(path)) << Error();
        return path;
    }

    spark3d::document::ComponentLibrary library;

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

TEST_F(DesktopElectronicsTest, WiringNeedsPlacedDevices) {
    Click(QStringLiteral("wiringButton"));
    EXPECT_NE(Error().find("no electronic device"), std::string::npos) << Error();
    ASSERT_TRUE(workspace.OpenFile(DeviceFile(TestDevice()))) << Error();
    Click(QStringLiteral("wiringButton"));
    EXPECT_NE(Error().find("a device itself"), std::string::npos) << Error();
}

TEST_F(DesktopElectronicsTest, WiresAreAddedChangedAndSaved) {
    Place("Power", Plug({"+12V", "GND"}), 0);
    Place("Lamp", Plug({"+12V", "GND", ""}), 100);
    const QString path = OpenAssembly();
    const auto list = [](QDialog& dialog, int row, int column) {
        return qobject_cast<QComboBox*>(dialog.findChild<QTableWidget*>(QStringLiteral("wiringTable"))->cellWidget(row, column));
    };
    const auto length = [](QDialog& dialog, int row) {
        return qobject_cast<QDoubleSpinBox*>(dialog.findChild<QTableWidget*>(QStringLiteral("wiringTable"))->cellWidget(row, 4));
    };
    ClickAndUse(QStringLiteral("wiringButton"), [&](QDialog& dialog) {
        auto* table = dialog.findChild<QTableWidget*>(QStringLiteral("wiringTable"));
        const auto* message = dialog.findChild<QLabel*>(QStringLiteral("wiringMessage"));
        EXPECT_TRUE(message->text().contains(QStringLiteral("No wire"))) << message->text().toStdString();
        dialog.findChild<QPushButton*>(QStringLiteral("addWire"))->click();
        ASSERT_EQ(table->rowCount(), 1);
        EXPECT_TRUE(message->text().contains(QStringLiteral("no ground wire"))) << message->text().toStdString();
        EXPECT_DOUBLE_EQ(length(dialog, 0)->value(), 120.0); // The plugs are 100 mm apart
        dialog.findChild<QPushButton*>(QStringLiteral("connectAllPins"))->click();
        ASSERT_EQ(table->rowCount(), 2); // Pin 1 was connected already, and only one plug has a pin 3
        EXPECT_TRUE(message->text().isEmpty()) << message->text().toStdString();
        length(dialog, 1)->setValue(2500.0);
        list(dialog, 1, 3)->setCurrentIndex(0);
        dialog.grab();
        dialog.findChild<QPushButton*>(QStringLiteral("addWire"))->click();
        table->setCurrentCell(0, 2);
        dialog.findChild<QPushButton*>(QStringLiteral("removeWire"))->click();
        ASSERT_EQ(table->rowCount(), 2);
        list(dialog, 0, 1)->setCurrentIndex(4); // Pin 3 of the lamp
        dialog.accept();
    });
    EXPECT_TRUE(workspace.IsModified());
    Run("file.save");
    EXPECT_FALSE(workspace.IsModified());
    Run("file.new");
    ASSERT_TRUE(workspace.OpenFile(path)) << Error();
    ClickAndUse(QStringLiteral("wiringButton"), [&](QDialog& dialog) {
        ASSERT_EQ(dialog.findChild<QTableWidget*>(QStringLiteral("wiringTable"))->rowCount(), 2);
        EXPECT_TRUE(list(dialog, 0, 0)->currentText().startsWith(QStringLiteral("Power:1  J1.2  (GND)")));
        EXPECT_EQ(list(dialog, 0, 1)->currentText(), QStringLiteral("Lamp:1  J1.3"));
        EXPECT_DOUBLE_EQ(list(dialog, 0, 3)->currentData().toDouble(), 0.08);
        EXPECT_DOUBLE_EQ(length(dialog, 0)->value(), 2500.0);
        dialog.accept();
    });
    EXPECT_FALSE(workspace.IsModified());
}

TEST_F(DesktopElectronicsTest, WireTakesItsLengthFromAHarness) {
    Place("Power", Plug({"+12V", "GND"}), 0);
    Place("Lamp", Plug({"+12V", "GND"}), 100);
    FeatureNode sketch;
    sketch.type = FeatureType::Sketch;
    sketch.sketch = std::make_shared<const spark3d::document::SketchData>(spark3d::tests::Drawing().Chain({{0, 0}, {400, 0}}, false).Data());
    ASSERT_TRUE(session.AddFeature(sketch).ok);
    workspace.RefreshFromDocument();
    ClickAndUse(QStringLiteral("harnessButton"), [this](QDialog& panel) { Accept(panel, {{"count", 2}, {"wireArea2", 1.5}, {"slack", 30}}); });
    const auto harness = session.ListFeatures().back();
    ASSERT_EQ(harness.type, FeatureType::Harness) << Error();

    ClickAndUse(QStringLiteral("wiringButton"), [](QDialog& dialog) {
        auto* table = dialog.findChild<QTableWidget*>(QStringLiteral("wiringTable"));
        dialog.findChild<QPushButton*>(QStringLiteral("connectAllPins"))->click();
        ASSERT_EQ(table->rowCount(), 2);
        auto* cable = qobject_cast<QComboBox*>(table->cellWidget(0, 2));
        ASSERT_EQ(cable->count(), 3);
        cable->setCurrentIndex(2);
        auto* length = qobject_cast<QDoubleSpinBox*>(table->cellWidget(0, 4));
        EXPECT_FALSE(length->isEnabled());
        EXPECT_NEAR(length->value(), 430.0, 0.1);
        dialog.accept();
    });
    ASSERT_TRUE(session.Undo().ok);
    workspace.RefreshFromDocument();
    Click(QStringLiteral("simulateCircuitButton"));
    EXPECT_NE(Error().find("harness of wire 1"), std::string::npos) << Error();
}

#ifdef SPARK3D_CIRCUIT_PROGRAM
TEST_F(DesktopElectronicsTest, WiredDevicesAreSimulatedTogether) {
    workspace.SetCircuitProgram(SPARK3D_CIRCUIT_PROGRAM);
    spark3d::electronics::Component lamp;
    lamp.reference = "R1";
    lamp.value = "12";
    lamp.pins = {{"1", "", "+12V", {}}, {"2", "", "GND", {}}};
    Place("Power", Plug({"+12V", "GND"}), 0);
    Place("Lamp", Plug({"+12V", "GND"}, {lamp}), 100);
    ClickAndUse(QStringLiteral("wiringButton"), [](QDialog& dialog) {
        dialog.findChild<QPushButton*>(QStringLiteral("connectAllPins"))->click();
        dialog.accept();
    });
    ClickAndUse(QStringLiteral("simulateCircuitButton"), [](QDialog& dialog) {
        const auto* supplies = dialog.findChild<QTableWidget*>(QStringLiteral("circuitSupplies"));
        ASSERT_EQ(supplies->rowCount(), 1);
        EXPECT_EQ(qobject_cast<QComboBox*>(supplies->cellWidget(0, 0))->currentText(), QStringLiteral("Power:1/+12V"));
        auto* start = dialog.findChild<QPushButton*>(QStringLiteral("startCircuit"));
        start->click();
        QElapsedTimer waited;
        for (waited.start(); !start->isEnabled() && waited.elapsed() < 30000;) {
            QApplication::processEvents(QEventLoop::AllEvents, 20);
        }
        const auto* message = dialog.findChild<QLabel*>(QStringLiteral("circuitMessage"));
        EXPECT_TRUE(message->text().startsWith(QStringLiteral("Done"))) << message->text().toStdString();
        const auto* parts = dialog.findChild<QTreeWidget*>(QStringLiteral("circuitParts"));
        ASSERT_EQ(parts->topLevelItemCount(), 4); // The lamp, two wires and the supply
        EXPECT_TRUE(parts->topLevelItem(1)->text(0).startsWith(QStringLiteral("Wire 1"))) << parts->topLevelItem(1)->text(0).toStdString();
        dialog.reject();
    });
}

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
