#include "desktop_test_fixture.hpp"
#include "arm_programs.hpp"
#include "device_program.hpp"
#include "display_program.hpp"
#include "esp32_programs.hpp"
#include "kicad_test_board.hpp"
#include "sketch_model_fixture.hpp"

#include "spark3d/document/browser_notes.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/length_unit.hpp"
#include "spark3d/document/linked_file.hpp"
#include "spark3d/electronics/circuit.hpp"
#include "spark3d/electronics/kicad.hpp"
#ifdef SPARK3D_HAS_KICAD_DEVICE
#include "spark3d/io/io_pipeline.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#endif

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QSlider>
#include <QSpinBox>
#include <QTabWidget>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTextBrowser>
#include <QTreeWidget>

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
        const QString path = folder.filePath(QStringLiteral("device.SPARK"));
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
        const std::filesystem::path path(folder.filePath(QString::fromStdString(name) + QStringLiteral(".SPARK")).toStdU16String());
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
        const QString path = folder.filePath(QStringLiteral("assembly.SPARK"));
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
        const QString file = folder.filePath(QStringLiteral("wires.csv"));
        bool isSaved = false;
        QMetaObject::invokeMethod(&dialog, "SaveList", Q_RETURN_ARG(bool, isSaved), Q_ARG(QString, file));
        EXPECT_TRUE(isSaved);
        QFile written(file);
        ASSERT_TRUE(written.open(QIODevice::ReadOnly));
        EXPECT_TRUE(written.readAll().contains("0.08,2500.0\n")); // The change just made is in it.
        QMetaObject::invokeMethod(&dialog, "SaveList", Q_RETURN_ARG(bool, isSaved), Q_ARG(QString, folder.filePath(QStringLiteral("none/wires.csv"))));
        EXPECT_FALSE(isSaved);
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
        EXPECT_TRUE(parts->topLevelItem(0)->text(3).startsWith(QLocale().toString(5))) << parts->topLevelItem(0)->text(3).toStdString();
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

TEST_F(DesktopElectronicsTest, PowerOfTheComponentsWarmsTheBoard) {
    workspace.SetCircuitProgram(SPARK3D_CIRCUIT_PROGRAM);
    const auto box = [this](const char* name, double dx, double dy, double dz, Vec3 at) {
        FeatureNode f;
        f.type = FeatureType::Box;
        f.name = name;
        f.parameters = {{"dx", dx}, {"dy", dy}, {"dz", dz}};
        f.origin = at;
        ASSERT_TRUE(session.AddFeature(f).ok);
    };
    box("Board", 40, 20, 1.6, {-20, -10, 0});
    box("R1 (100)", 3, 2, 0.5, {-12, -1, 1.6});
    spark3d::electronics::Device device;
    device.thickness = 1.6;
    const auto resistor = [&device](const char* reference, const char* value, const char* to, double x, bool onBottom) {
        auto& r = device.components.emplace_back();
        r.reference = reference;
        r.value = value;
        r.onBottom = onBottom;
        r.pins = {{"1", "", "VCC", {x - 1.0, 0, 0}}, {"2", "", to, {x + 1.0, 0, 0}}};
    };
    resistor("R1", "100", "GND", -10.5, false);
    resistor("R2", "250", "GND", 8, true);
    resistor("R3", "10M", "GND", 0, false); // Makes no heat worth mentioning
    auto state = session.ExportState();
    state.properties["device"] = Serialize(device);
    const QString path = folder.filePath(QStringLiteral("warm.SPARK"));
    ASSERT_TRUE(spark3d::document::SaveDocument(state, std::filesystem::path(path.toStdU16String())));
    ASSERT_TRUE(workspace.OpenFile(path)) << Error();

    const auto addHeat = [this](int cooledBy) {
        ClickAndUse(QStringLiteral("simulateCircuitButton"), [this, cooledBy](QDialog& dialog) {
            auto* heat = dialog.findChild<QPushButton*>(QStringLiteral("boardHeat"));
            ASSERT_NE(heat, nullptr);
            EXPECT_FALSE(heat->isEnabled());
            auto* start = dialog.findChild<QPushButton*>(QStringLiteral("startCircuit"));
            start->click();
            QElapsedTimer waited;
            for (waited.start(); !start->isEnabled() && waited.elapsed() < 30000;) {
                QApplication::processEvents(QEventLoop::AllEvents, 20);
            }
            ASSERT_TRUE(heat->isEnabled());
            QTimer::singleShot(0, [this, cooledBy]() {
                auto* panel = OpenDialog();
                ASSERT_NE(panel, nullptr);
                const auto* note = panel->findChild<QLabel*>(QStringLiteral("boardHeatNote"));
                ASSERT_NE(note, nullptr);
                panel->findChild<QComboBox*>(QStringLiteral("cooledBy"))->setCurrentIndex(cooledBy);
                EXPECT_TRUE(note->text().contains(QLocale().toString(0.349, 'g', 3))) << note->text().toStdString();
                panel->accept();
            });
            heat->click();
        });
    };
    addHeat(2); // A fixed number
    const auto* study = Row("Board Heat");
    ASSERT_NE(study, nullptr) << Error();
    ASSERT_EQ(study->childCount(), 4); // The material, two resistors and the air
    EXPECT_EQ(study->child(1)->text(0), QStringLiteral("R1"));
    EXPECT_TRUE(study->child(1)->toolTip(0).contains(QStringLiteral("at (-10.5, 0, 1.6)"))) << study->child(1)->toolTip(0).toStdString();
    EXPECT_TRUE(study->child(2)->toolTip(0).contains(QStringLiteral("at (8, 0, 0)"))) << study->child(2)->toolTip(0).toStdString();
    Click(QStringLiteral("solveButton"));
    if (Error().find("not installed") != std::string::npos) {
        GTEST_SKIP() << Error();
    }
    EXPECT_TRUE(Error().empty()) << Error();
    const auto celsius = [this](int row) {
        const QString text = Row("Board Heat")->child(row)->text(0);
        EXPECT_TRUE(text.endsWith(QStringLiteral(" °C"))) << text.toStdString();
        return QLocale().toDouble(text.section(QLatin1Char(' '), 1, 1));
    };
    // 0.35 W leave through 17.9 cm2, which makes the board 19.5 K warmer than the air on average.
    EXPECT_GT(celsius(1), celsius(2));
    EXPECT_GT(celsius(1), 44.0);
    EXPECT_LT(celsius(1), 100.0);

    // The same in moving air, which needs no number for the cooling. R1 is a part of its own, R2 has no shape.
    addHeat(1);
    const auto* cooled = Row("Board Heat 2");
    ASSERT_NE(cooled, nullptr) << Error();
    EXPECT_NE(Row("Air at 25 °C"), nullptr);
    EXPECT_NE(Row("Wind"), nullptr);
    ClickAndAccept(QStringLiteral("meshSettingsButton"), {{"elementSize", 1.5}});
    Click(QStringLiteral("solveButton"));
    EXPECT_TRUE(Error().empty()) << Error();
    EXPECT_TRUE(QString::fromStdString(status).contains(QStringLiteral("The hottest part is R1"))) << status;
    const double warm = QLocale().toDouble(QString::fromStdString(status).section(QStringLiteral(" with "), 1).section(QLatin1Char(' '), 0, 0));
    EXPECT_GT(warm, 30.0);
    EXPECT_LT(warm, 80.0);
    if (const auto to = qEnvironmentVariable("SPARK3D_SCREENSHOTS"); !to.isEmpty()) {
        workspace.grab().save(to + QStringLiteral("/board_heat.png"));
    }

    // The parts carry the names from the board until the user gives them others.
    const std::string part = session.ListBodies().back().id;
    EXPECT_EQ(workspace.NameOfPart(part), QStringLiteral("R1 (100)"));
    auto notes = spark3d::document::ReadBrowserNotes(session);
    notes.bodyNames[part] = "Heater";
    ASSERT_TRUE(spark3d::document::StoreBrowserNotes(session, notes));
    EXPECT_EQ(workspace.NameOfPart(part), QStringLiteral("Heater"));
}

TEST_F(DesktopElectronicsTest, SwitchIsPressedAndTheDisplayShowsIt) {
    workspace.SetCircuitProgram(SPARK3D_CIRCUIT_PROGRAM);
    spark3d::electronics::Device device;
    const auto part = [&device](std::string reference, std::string value, const std::vector<std::vector<std::string>>& pins) {
        auto& component = device.components.emplace_back();
        component.reference = std::move(reference);
        component.value = std::move(value);
        for (const auto& pin : pins) {
            component.pins.push_back({pin[0], pin[1], pin[2], {}});
        }
    };
    part("U1", "ATmega328P-PU", {{"7", "VCC", "VCC"}, {"8", "GND", "GND"}, {"14", "PB0", "RS"}, {"15", "PB1", "EN"}, {"6", "PD4", "D4"}, {"11", "PD5", "D5"},
                                 {"12", "PD6", "D6"}, {"13", "PD7", "D7"}, {"4", "PD2", "BUTTON"}, {"27", "PC4", "SDA"}, {"28", "PC5", "SCL"}});
    part("DS1", "LCD1602", {{"1", "VSS", "GND"}, {"2", "VDD", "VCC"}, {"4", "RS", "RS"}, {"6", "E", "EN"}, {"11", "D4", "D4"}, {"12", "D5", "D5"},
                            {"13", "D6", "D6"}, {"14", "D7", "D7"}});
    part("DS2", "LCD2004_I2C", {{"1", "GND", "GND"}, {"2", "VCC", "VCC"}, {"3", "SDA", "SDA"}, {"4", "SCL", "SCL"}});
    part("DS3", "OLED SSD1306", {{"1", "GND", "GND"}, {"2", "VCC", "VCC"}, {"3", "SCL", "SCL"}, {"4", "SDA", "SDA"}});
    part("SW1", "SW_Push", {{"1", "1", "BUTTON"}, {"2", "2", "GND"}});
    part("RV1", "10k", {{"1", "1", "GND"}, {"2", "2", "SET"}, {"3", "3", "VCC"}});
    part("R1", "1k", {{"1", "", "SET"}, {"2", "", "GND"}});
    const QString path = DeviceFile(Serialize(device));
    const QString program = folder.filePath(QStringLiteral("display_program.hex"));
    {
        QFile out(program);
        ASSERT_TRUE(out.open(QIODevice::WriteOnly));
        out.write(kDisplayProgram);
    }
    ASSERT_TRUE(workspace.OpenFile(path)) << Error();
    ClickAndUse(QStringLiteral("simulateCircuitButton"), [&](QDialog& dialog) {
        const auto* message = dialog.findChild<QLabel*>(QStringLiteral("circuitMessage"));
        auto* pages = dialog.findChild<QTabWidget*>();
        const int before = pages->count();
        bool loaded = false;
        QMetaObject::invokeMethod(&dialog, "LoadProgram", Q_RETURN_ARG(bool, loaded), Q_ARG(QString, QStringLiteral("U1")), Q_ARG(QString, program));
        ASSERT_TRUE(loaded);
        qobject_cast<QDoubleSpinBox*>(dialog.findChild<QTableWidget*>(QStringLiteral("circuitPrograms"))->cellWidget(0, 2))->setValue(16.0);
        dialog.findChild<QDoubleSpinBox*>(QStringLiteral("circuitTime"))->setValue(180.0);

        auto* operations = dialog.findChild<QTableWidget*>(QStringLiteral("circuitOperations"));
        ASSERT_NE(operations, nullptr);
        ASSERT_EQ(operations->rowCount(), 2);
        qobject_cast<QComboBox*>(operations->cellWidget(0, 1))->setCurrentIndex(2);
        auto* from = qobject_cast<QDoubleSpinBox*>(operations->cellWidget(0, 2));
        auto* until = qobject_cast<QDoubleSpinBox*>(operations->cellWidget(0, 3));
        EXPECT_TRUE(from->isEnabled());
        from->setValue(140.0);
        until->setValue(100.0);
        qobject_cast<QDoubleSpinBox*>(operations->cellWidget(1, 1))->setValue(20.0);
        auto* start = dialog.findChild<QPushButton*>(QStringLiteral("startCircuit"));
        start->click();
        EXPECT_TRUE(message->text().contains(QStringLiteral("SW1"))) << message->text().toStdString();
        until->setValue(1000.0); // Longer than the simulation

        start->click();
        QElapsedTimer waited;
        for (waited.start(); !start->isEnabled() && waited.elapsed() < 60000;) {
            QApplication::processEvents(QEventLoop::AllEvents, 20);
        }
        EXPECT_TRUE(message->text().startsWith(QStringLiteral("Done"))) << message->text().toStdString();
        ASSERT_EQ(pages->count(), before + 1);
        pages->setCurrentIndex(before);
        auto* list = dialog.findChild<QComboBox*>(QStringLiteral("circuitScreenList"));
        auto* time = dialog.findChild<QSlider*>(QStringLiteral("circuitScreenTime"));
        const auto* screen = dialog.findChild<QWidget*>(QStringLiteral("circuitScreen"));
        ASSERT_EQ(list->count(), 3);
        EXPECT_EQ(screen->accessibleDescription(), QStringLiteral("Hello SPARK3D   \n  Pressed       \n"));
        time->setValue(600);
        EXPECT_EQ(screen->accessibleDescription(), QStringLiteral("Hello SPARK3D   \n  Line 2        \n"));
        for (int i = 0; i < list->count(); ++i) {
            list->setCurrentIndex(i);
            const auto picture = dialog.grab();
            EXPECT_FALSE(picture.isNull());
            if (const auto to = qEnvironmentVariable("SPARK3D_SCREENSHOTS"); !to.isEmpty()) {
                picture.save(to + QStringLiteral("/display%1.png").arg(i));
            }
        }
        dialog.reject();
    });
    Run("file.save");
    Run("file.new");
    ASSERT_TRUE(workspace.OpenFile(path)) << Error();
    ClickAndUse(QStringLiteral("simulateCircuitButton"), [](QDialog& dialog) {
        auto* operations = dialog.findChild<QTableWidget*>(QStringLiteral("circuitOperations"));
        EXPECT_EQ(qobject_cast<QComboBox*>(operations->cellWidget(0, 1))->currentIndex(), 2);
        EXPECT_DOUBLE_EQ(qobject_cast<QDoubleSpinBox*>(operations->cellWidget(0, 2))->value(), 140.0);
        EXPECT_DOUBLE_EQ(qobject_cast<QDoubleSpinBox*>(operations->cellWidget(1, 1))->value(), 20.0);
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

#if defined(SPARK3D_CIRCUIT_PROGRAM)
TEST_F(DesktopElectronicsTest, ArmChipAsksForRenodeAndRunsAProgram) {
    workspace.SetCircuitProgram(SPARK3D_CIRCUIT_PROGRAM);
    spark3d::electronics::Device device;
    device.name = "Blinker";
    auto& chip = device.components.emplace_back();
    chip.reference = "U1";
    chip.value = "STM32F072RBTx";
    chip.pins = {{"1", "VDD", "VDD", {}}, {"2", "VSS", "GND", {}}, {"3", "PA5", "LED", {}}};
    auto& resistor = device.components.emplace_back();
    resistor.reference = "R1";
    resistor.value = "1k";
    resistor.pins = {{"1", "", "LED", {}}, {"2", "", "GND", {}}};
    ASSERT_TRUE(workspace.OpenFile(DeviceFile(Serialize(device)))) << Error();

    const QString program = folder.filePath(QStringLiteral("arm.hex"));
    {
        QFile out(program);
        ASSERT_TRUE(out.open(QIODevice::WriteOnly));
        out.write(kSTM32F072Program);
    }
    // An empty folder, and one that looks like an unpacked Renode
    QDir(folder.path()).mkpath(QStringLiteral("empty"));
    QDir(folder.path()).mkpath(QStringLiteral("unpacked/renode_1.17.1-portable"));
    for (const char* name : {"renode", "renode.exe"}) {
        QFile out(folder.filePath(QStringLiteral("unpacked/renode_1.17.1-portable/") + QLatin1String(name)));
        ASSERT_TRUE(out.open(QIODevice::WriteOnly));
    }

    const QByteArray tools = qgetenv("SPARK3D_TOOLCHAINS_DIR");
    qunsetenv("SPARK3D_TOOLCHAINS_DIR");
    const QTemporaryDir settings; // Not those of the person
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    if (spark3d::electronics::FindRenode().empty()) {
        ClickAndUse(QStringLiteral("simulateCircuitButton"), [&](QDialog& dialog) {
            const auto* row = dialog.findChild<QWidget*>(QStringLiteral("renodeRow"));
            ASSERT_NE(row, nullptr);
            EXPECT_FALSE(row->isHidden());
            const auto use = [&](const char* name) {
                bool done = false;
                QMetaObject::invokeMethod(&dialog, "UseRenode", Q_RETURN_ARG(bool, done), Q_ARG(QString, folder.filePath(QLatin1String(name))));
                return done;
            };
            EXPECT_FALSE(use("empty"));
            EXPECT_FALSE(row->isHidden());
            EXPECT_TRUE(use("unpacked"));
            EXPECT_TRUE(row->isHidden());
            dialog.reject();
        });
    }
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, folder.path()); // Without the choice made above
    qputenv("SPARK3D_TOOLCHAINS_DIR", tools);
    if (spark3d::electronics::FindRenode().empty()) {
        GTEST_SKIP() << "Renode is not installed";
    }
    ClickAndUse(QStringLiteral("simulateCircuitButton"), [&](QDialog& dialog) {
        EXPECT_TRUE(dialog.findChild<QWidget*>(QStringLiteral("renodeRow"))->isHidden());
        bool loaded = false;
        QMetaObject::invokeMethod(&dialog, "LoadProgram", Q_RETURN_ARG(bool, loaded), Q_ARG(QString, QStringLiteral("U1")), Q_ARG(QString, program));
        EXPECT_TRUE(loaded);
        dialog.findChild<QDoubleSpinBox*>(QStringLiteral("circuitTime"))->setValue(3.0);
        auto* start = dialog.findChild<QPushButton*>(QStringLiteral("startCircuit"));
        start->click();
        QElapsedTimer waited;
        for (waited.start(); !start->isEnabled() && waited.elapsed() < 120000;) {
            QApplication::processEvents(QEventLoop::AllEvents, 20);
        }
        const auto* message = dialog.findChild<QLabel*>(QStringLiteral("circuitMessage"));
        EXPECT_TRUE(message->text().startsWith(QStringLiteral("Done"))) << message->text().toStdString();
        EXPECT_FALSE(dialog.findChild<QPlainTextEdit*>(QStringLiteral("circuitSerial"))->toPlainText().trimmed().isEmpty());
        dialog.reject();
    });
}

TEST_F(DesktopElectronicsTest, ProgramOfARaspberryPiRunsOnlyWhenItIsAllowed) {
    workspace.SetCircuitProgram(SPARK3D_CIRCUIT_PROGRAM);
    const QTemporaryDir settings;
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    spark3d::electronics::Device device;
    device.name = "Blinker";
    auto& pi = device.components.emplace_back();
    pi.reference = "J1";
    pi.value = "Raspberry Pi 5";
    for (int i = 1; i <= 40; ++i) {
        pi.pins.push_back({std::to_string(i), "", i == 2 ? "+5V" : i == 6 ? "GND" : i == 11 ? "LED" : "", {}});
    }
    auto& resistor = device.components.emplace_back();
    resistor.reference = "R1";
    resistor.value = "1k";
    resistor.pins = {{"1", "", "LED", {}}, {"2", "", "GND", {}}};
    auto& plug = device.components.emplace_back();
    plug.reference = "J2";
    plug.value = "Supply";
    plug.pins = {{"1", "", "+5V", {}}, {"2", "", "GND", {}}};
    ASSERT_TRUE(workspace.OpenFile(DeviceFile(Serialize(device)))) << Error();
    const auto write = [this](const char* name, const char* text) {
        QFile out(folder.filePath(QLatin1String(name)));
        EXPECT_TRUE(out.open(QIODevice::WriteOnly));
        out.write(text);
        return out.fileName();
    };
    const QString first = write("blink.py", "import RPi.GPIO as GPIO\nGPIO.setmode(GPIO.BCM)\nGPIO.setup(17, GPIO.OUT, initial=1)\nprint('Ready')\n");
    const QString second = write("other.py", "print('Other')\n");

    ClickAndUse(QStringLiteral("simulateCircuitButton"), [&](QDialog& dialog) {
        const auto load = [&](const QString& file) {
            bool loaded = false;
            QMetaObject::invokeMethod(&dialog, "LoadProgram", Q_RETURN_ARG(bool, loaded), Q_ARG(QString, QStringLiteral("J1")), Q_ARG(QString, file));
            return loaded;
        };
        const auto* permission = dialog.findChild<QWidget*>(QStringLiteral("permissionRow"));
        ASSERT_NE(permission, nullptr);
        EXPECT_TRUE(permission->isHidden());
        ASSERT_TRUE(load(first));
        EXPECT_FALSE(permission->isHidden());
        auto* allow = dialog.findChild<QCheckBox*>(QStringLiteral("allowProgram"));
        EXPECT_FALSE(allow->isChecked());
        dialog.findChild<QDoubleSpinBox*>(QStringLiteral("circuitTime"))->setValue(20.0);
        auto* start = dialog.findChild<QPushButton*>(QStringLiteral("startCircuit"));
        const auto* message = dialog.findChild<QLabel*>(QStringLiteral("circuitMessage"));
        start->click();
        EXPECT_TRUE(start->isEnabled());
        EXPECT_TRUE(message->text().contains(QStringLiteral("really run"))) << message->text().toStdString();

        allow->click();
        ASSERT_TRUE(load(second)); // The yes was for the first one.
        EXPECT_FALSE(allow->isChecked());
        ASSERT_TRUE(load(first));
        EXPECT_TRUE(allow->isChecked());
        if (!spark3d::electronics::FindPython().empty()) {
            start->click();
            QElapsedTimer waited;
            for (waited.start(); !start->isEnabled() && waited.elapsed() < 120000;) {
                QApplication::processEvents(QEventLoop::AllEvents, 20);
            }
            EXPECT_TRUE(message->text().startsWith(QStringLiteral("Done"))) << message->text().toStdString();
            EXPECT_EQ(dialog.findChild<QPlainTextEdit*>(QStringLiteral("circuitSerial"))->toPlainText().trimmed().toStdString(), "Ready");
        }
        allow->click();
        ASSERT_TRUE(load(first));
        EXPECT_FALSE(allow->isChecked());
        dialog.reject();
    });
}

TEST_F(DesktopElectronicsTest, PicoAsksForNodeAndRunsItsProgram) {
    workspace.SetCircuitProgram(SPARK3D_CIRCUIT_PROGRAM);
    spark3d::electronics::Device device;
    device.name = "Blinker";
    auto& pico = device.components.emplace_back();
    pico.reference = "U1";
    pico.value = "Raspberry Pi Pico";
    pico.pins = {{"40", "VBUS", "USB", {}}, {"39", "VSYS", "VSYS", {}}, {"36", "3V3", "+3V3", {}}, {"38", "GND", "GND", {}}, {"20", "GP15", "ECHO", {}}};
    while (pico.pins.size() < 40) {
        pico.pins.push_back({"", "", "", {}});
    }
    auto& resistor = device.components.emplace_back();
    resistor.reference = "R1";
    resistor.value = "1k";
    resistor.pins = {{"1", "", "ECHO", {}}, {"2", "", "GND", {}}};
    auto& plug = device.components.emplace_back();
    plug.reference = "J1";
    plug.value = "Supply";
    plug.pins = {{"1", "", "USB", {}}, {"2", "", "GND", {}}};
    ASSERT_TRUE(workspace.OpenFile(DeviceFile(Serialize(device)))) << Error();

    const QString program = folder.filePath(QStringLiteral("pico.hex"));
    {
        QFile out(program);
        ASSERT_TRUE(out.open(QIODevice::WriteOnly));
        out.write(kRP2040Program);
    }
    QDir(folder.path()).mkpath(QStringLiteral("empty"));
    QDir(folder.path()).mkpath(QStringLiteral("unpacked/node-v24/bin"));
    for (const char* name : {"bin/node", "node.exe"}) {
        QFile out(folder.filePath(QStringLiteral("unpacked/node-v24/") + QLatin1String(name)));
        ASSERT_TRUE(out.open(QIODevice::WriteOnly));
    }
    const QByteArray path = qgetenv("PATH");
    qputenv("PATH", QFile::encodeName(folder.filePath(QStringLiteral("empty"))));
    if (spark3d::electronics::FindNode().empty()) { // Unless it is in a usual folder
        ClickAndUse(QStringLiteral("simulateCircuitButton"), [&](QDialog& dialog) {
            EXPECT_EQ(dialog.findChild<QWidget*>(QStringLiteral("renodeRow")), nullptr);
            const auto* row = dialog.findChild<QWidget*>(QStringLiteral("nodeRow"));
            ASSERT_NE(row, nullptr);
            EXPECT_FALSE(row->isHidden());
            const auto use = [&](const char* name) {
                bool done = false;
                QMetaObject::invokeMethod(&dialog, "UseNode", Q_RETURN_ARG(bool, done), Q_ARG(QString, folder.filePath(QLatin1String(name))));
                return done;
            };
            EXPECT_FALSE(use("empty"));
            EXPECT_FALSE(row->isHidden());
            EXPECT_TRUE(use("unpacked"));
            EXPECT_TRUE(row->isHidden());
            dialog.reject();
        });
    }
    qputenv("PATH", path);
    const QTemporaryDir settings; // Without the choice made above
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    if (spark3d::electronics::FindNode().empty()) {
        GTEST_SKIP() << "Node.js is not installed";
    }
    ClickAndUse(QStringLiteral("simulateCircuitButton"), [&](QDialog& dialog) {
        EXPECT_TRUE(dialog.findChild<QWidget*>(QStringLiteral("nodeRow"))->isHidden());
        bool loaded = false;
        QMetaObject::invokeMethod(&dialog, "LoadProgram", Q_RETURN_ARG(bool, loaded), Q_ARG(QString, QStringLiteral("U1")), Q_ARG(QString, program));
        EXPECT_TRUE(loaded);
        dialog.findChild<QDoubleSpinBox*>(QStringLiteral("circuitTime"))->setValue(5.0);
        auto* start = dialog.findChild<QPushButton*>(QStringLiteral("startCircuit"));
        start->click();
        QElapsedTimer waited;
        for (waited.start(); !start->isEnabled() && waited.elapsed() < 120000;) {
            QApplication::processEvents(QEventLoop::AllEvents, 20);
        }
        const auto* message = dialog.findChild<QLabel*>(QStringLiteral("circuitMessage"));
        EXPECT_TRUE(message->text().startsWith(QStringLiteral("Done"))) << message->text().toStdString();
        const auto serial = dialog.findChild<QPlainTextEdit*>(QStringLiteral("circuitSerial"))->toPlainText().toStdString();
        EXPECT_NE(serial.find("Ready"), std::string::npos) << serial;
        dialog.reject();
    });
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, folder.path());
}

TEST_F(DesktopElectronicsTest, APlcHasTheUnitOfTheDocumentBefore) {
    AddBox(10, 10, 10);
    ASSERT_TRUE(spark3d::document::SetUnit(session, spark3d::document::LengthUnit::Inch).ok);
    ClickAndUse(QStringLiteral("newPlcButton"), [](QDialog& panel) { panel.accept(); });
    EXPECT_GT(session.ListBodies().size(), 1U) << Error();
    EXPECT_EQ(spark3d::document::UnitOf(session), spark3d::document::LengthUnit::Inch);
}

TEST_F(DesktopElectronicsTest, PlcProgramIsWrittenFromAnExample) {
    ClickAndUse(QStringLiteral("newPlcButton"), [](QDialog& panel) { panel.accept(); });
    const QString saved = folder.filePath(QStringLiteral("blink.st"));
    ClickAndUse(QStringLiteral("simulateCircuitButton"), [&](QDialog& dialog) {
        auto* edit = dialog.findChild<QPushButton*>(QStringLiteral("editPlcProgram"));
        ASSERT_NE(edit, nullptr);
        QTimer::singleShot(0, &dialog, [&]() {
            auto* editor = dialog.findChild<QDialog*>(QStringLiteral("plcEditor"));
            ASSERT_NE(editor, nullptr);
            auto* examples = editor->findChild<QComboBox*>(QStringLiteral("plcExamples"));
            auto* text = editor->findChild<QPlainTextEdit*>(QStringLiteral("plcText"));
            auto* state = editor->findChild<QLabel*>(QStringLiteral("plcState"));
            auto* use = editor->findChild<QPushButton*>(QStringLiteral("plcUse"));
            EXPECT_TRUE(use->isEnabled()) << "the empty program runs";
            emit examples->activated(1);
            EXPECT_TRUE(text->toPlainText().contains(QStringLiteral("NOT Lamp")));
            EXPECT_EQ(state->text(), QStringLiteral("The program can run."));
            bool done = false;
            QMetaObject::invokeMethod(editor, "Save", Q_RETURN_ARG(bool, done), Q_ARG(QString, saved));
            EXPECT_TRUE(done);

            // A mistake is found while typing, and its line is one click away.
            const QString good = text->toPlainText();
            text->setPlainText(QString(good).replace(QStringLiteral("NOT Lamp"), QStringLiteral("NOT Lamb")));
            EXPECT_FALSE(use->isEnabled());
            QElapsedTimer waited;
            for (waited.start(); !state->text().startsWith(QStringLiteral("Line ")) && waited.elapsed() < 10000;) {
                QApplication::processEvents(QEventLoop::AllEvents, 20);
            }
            EXPECT_TRUE(state->text().startsWith(QStringLiteral("Line 9"))) << state->text().toStdString();
            editor->findChild<QPushButton*>(QStringLiteral("plcToMistake"))->click();
            EXPECT_EQ(text->textCursor().blockNumber(), 8);
            if (const QString file = qEnvironmentVariable("SPARK3D_PLC_EDITOR_PICTURE"); !file.isEmpty()) {
                editor->grab().save(file);
            }
            text->setPlainText(good);
            for (waited.start(); !use->isEnabled() && waited.elapsed() < 10000;) {
                QApplication::processEvents(QEventLoop::AllEvents, 20);
            }
            use->click();
        });
        edit->click();
        auto* table = dialog.findChild<QTableWidget*>(QStringLiteral("circuitPrograms"));
        EXPECT_EQ(qobject_cast<QPushButton*>(table->cellWidget(0, 1))->text(), QStringLiteral("blink.st"));
        dialog.reject();
    });
    QFile file(saved);
    ASSERT_TRUE(file.open(QIODevice::ReadOnly));
    EXPECT_TRUE(file.readAll().contains("END_CONFIGURATION"));
}

#ifdef SPARK3D_CIRCUIT_PROGRAM
TEST_F(DesktopElectronicsTest, PlcIsMadeAndRunsItsProgram) {
    workspace.SetCircuitProgram(SPARK3D_CIRCUIT_PROGRAM);
    AddBox(10, 10, 10); // Stays open in a tab of its own.
    ClickAndUse(QStringLiteral("newPlcButton"), [](QDialog& panel) {
        panel.findChild<QSpinBox*>(QStringLiteral("plcInputs"))->setValue(4);
        panel.findChild<QSpinBox*>(QStringLiteral("plcOutputs"))->setValue(3);
        panel.accept();
    });
    EXPECT_EQ(session.ListBodies().size(), 3u) << Error();
    EXPECT_FALSE(workspace.findChildren<QToolButton*>(QStringLiteral("otherDocumentTab")).isEmpty());

    const auto write = [&](const char* name, const char* content) {
        const QString path = folder.filePath(QLatin1String(name));
        QFile out(path);
        EXPECT_TRUE(out.open(QIODevice::WriteOnly));
        out.write(content);
        return path;
    };
    const QString bad = write("bad.st", "PROGRAM Main\nx := 1;\nEND_PROGRAM");
    const QString good = write("good.st", "PROGRAM Main VAR q AT %QX0.1 : BOOL; END_VAR q := TRUE; END_PROGRAM\n"
                                          "CONFIGURATION C RESOURCE R ON PLC TASK T(INTERVAL := T#20ms, PRIORITY := 1); PROGRAM P WITH T : Main; END_RESOURCE END_CONFIGURATION");
    ClickAndUse(QStringLiteral("simulateCircuitButton"), [&](QDialog& dialog) {
        const auto load = [&dialog](const QString& file) {
            bool loaded = false;
            QMetaObject::invokeMethod(&dialog, "LoadProgram", Q_RETURN_ARG(bool, loaded), Q_ARG(QString, QStringLiteral("PLC1")), Q_ARG(QString, file));
            return loaded;
        };
        const auto* message = dialog.findChild<QLabel*>(QStringLiteral("circuitMessage"));
        EXPECT_FALSE(load(bad));
        EXPECT_TRUE(message->text().contains(QStringLiteral("Line 2"))) << message->text().toStdString();
        EXPECT_TRUE(load(good));
        EXPECT_EQ(dialog.findChild<QWidget*>(QStringLiteral("boardHeat")), nullptr);
        auto* start = dialog.findChild<QPushButton*>(QStringLiteral("startCircuit"));
        start->click();
        QElapsedTimer waited;
        for (waited.start(); !start->isEnabled() && waited.elapsed() < 60000;) {
            QApplication::processEvents(QEventLoop::AllEvents, 20);
        }
        EXPECT_TRUE(message->text().startsWith(QStringLiteral("Done"))) << message->text().toStdString();
        if (const QString file = qEnvironmentVariable("SPARK3D_PLC_PICTURE"); !file.isEmpty()) {
            dialog.grab().save(file);
        }
        dialog.reject();
    });
}
#endif

#ifdef SPARK3D_ESP32_SIMULATION
TEST_F(DesktopElectronicsTest, Esp32RunsItsProgram) {
    workspace.SetCircuitProgram(SPARK3D_CIRCUIT_PROGRAM);
    spark3d::electronics::Component chip;
    chip.reference = "U1";
    chip.value = "ESP32-C3-WROOM-02";
    chip.pins = {{"1", "3V3", "+3V3", {}}, {"2", "GND", "GND", {}}, {"3", "IO5", "LED", {}}};
    while (chip.pins.size() < 19) {
        chip.pins.push_back({"", "", "", {}});
    }
    spark3d::electronics::Component resistor;
    resistor.reference = "R1";
    resistor.value = "1k";
    resistor.pins = {{"1", "", "LED", {}}, {"2", "", "GND", {}}};
    ASSERT_TRUE(workspace.OpenFile(DeviceFile(Serialize(Plug({"+3V3", "GND"}, {chip, resistor}))))) << Error();

    const auto write = [&](const char* name, const char* content) {
        const QString path = folder.filePath(QLatin1String(name));
        QFile out(path);
        EXPECT_TRUE(out.open(QIODevice::WriteOnly));
        out.write(content);
        return path;
    };
    const QString program = write("esp32.hex", kESP32C3Program);
    ClickAndUse(QStringLiteral("simulateCircuitButton"), [&](QDialog& dialog) {
        // Nothing has to be installed for it.
        EXPECT_EQ(dialog.findChild<QWidget*>(QStringLiteral("renodeRow")), nullptr);
        EXPECT_EQ(dialog.findChild<QWidget*>(QStringLiteral("nodeRow")), nullptr);
        bool loaded = false;
        QMetaObject::invokeMethod(&dialog, "LoadProgram", Q_RETURN_ARG(bool, loaded), Q_ARG(QString, QStringLiteral("U1")), Q_ARG(QString, program));
        EXPECT_TRUE(loaded);
        dialog.findChild<QDoubleSpinBox*>(QStringLiteral("circuitTime"))->setValue(20.0);
        auto* start = dialog.findChild<QPushButton*>(QStringLiteral("startCircuit"));
        start->click();
        QElapsedTimer waited;
        for (waited.start(); !start->isEnabled() && waited.elapsed() < 120000;) {
            QApplication::processEvents(QEventLoop::AllEvents, 20);
        }
        const auto* message = dialog.findChild<QLabel*>(QStringLiteral("circuitMessage"));
        EXPECT_TRUE(message->text().startsWith(QStringLiteral("Done"))) << message->text().toStdString();
        const auto serial = dialog.findChild<QPlainTextEdit*>(QStringLiteral("circuitSerial"))->toPlainText().toStdString();
        EXPECT_NE(serial.find("Ready"), std::string::npos) << serial;
        dialog.reject();
    });
}
#endif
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
    ImportHere(board);
    EXPECT_EQ(session.ListBodies().size(), 3u);
    EXPECT_NE(Error().find("Imported the shape"), std::string::npos) << Error();
}

#if defined(SPARK3D_HAS_KICAD_DEVICE) && !defined(_WIN32)
/// Stands in for KiCad: it gives the STEP file that lies beside the board.
class DesktopBoardUpdateTest : public DesktopElectronicsTest {
protected:
    DesktopBoardUpdateTest() {
        const QString program = folder.filePath(QStringLiteral("kicad-cli"));
        Write(program, "#!/bin/sh\nfor a in \"$@\"; do case \"$a\" in --output=*) out=\"${a#--output=}\";; esac; last=\"$a\"; done\n"
                       "cp \"${last%.kicad_pcb}.step\" \"$out\"\n");
        QFile::setPermissions(program, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        qputenv("PATH", QFile::encodeName(folder.path()) + ':' + path_);
        qputenv("SPARK3D_TOOLCHAINS_DIR", QFile::encodeName(folder.path())); // Not the KiCad that comes with SPARK3D
    }
    ~DesktopBoardUpdateTest() override {
        qputenv("PATH", path_);
        toolchains_.isNull() ? qunsetenv("SPARK3D_TOOLCHAINS_DIR") : qputenv("SPARK3D_TOOLCHAINS_DIR", toolchains_);
    }

    static void Write(const QString& path, const std::string& text) {
        QFile file(path);
        ASSERT_TRUE(file.open(QIODevice::WriteOnly));
        file.write(QByteArray::fromStdString(text));
    }

    struct Block {
        std::string name;
        spark3d::kernel::Vec3 at;
        double size = 2.0;
    };
    /// Writes the board, and the shape that KiCad would make of it.
    void MakeBoard(const std::string& text, const std::vector<Block>& components) {
        using spark3d::kernel::KernelAdapter;
        spark3d::io::AssemblyDocument model;
        const auto add = [&model](const std::string& name, const spark3d::kernel::Vec3& corner, double dx, double dy, double dz) {
            const auto shape = KernelAdapter::MakeBox(dx, dy, dz, corner);
            ASSERT_TRUE(shape) << shape.error;
            spark3d::io::AssemblyNode node;
            node.name = name;
            node.shape = shape.value;
            model.roots.push_back(node);
        };
        add("tester PCB", {-20, -10, 0}, 40, 20, 1.2);
        for (const auto& block : components) {
            add(block.name, block.at, block.size, 1, 1);
        }
        Write(Board(), text);
        const auto made = spark3d::io::IoPipeline::ExportStep(model, std::filesystem::path(folder.filePath(QStringLiteral("tester.step")).toStdU16String()));
        ASSERT_TRUE(made) << made.error;
    }

    void SaveAs(const QString& file) {
        if (!QFile::exists(file)) {
            PickFile(file);
        }
        Run("file.save");
        EXPECT_FALSE(workspace.IsModified()) << Error();
    }

    [[nodiscard]] QString Board() const { return folder.filePath(QStringLiteral("tester.kicad_pcb")); }

    [[nodiscard]] std::vector<std::string> Names() const {
        std::vector<std::string> names;
        for (const auto& body : session.ListBodies()) {
            names.push_back(body.name);
        }
        return names;
    }

    [[nodiscard]] spark3d::kernel::BoundingBox BoxOf(const std::string& name) const {
        for (const auto& body : session.ListBodies()) {
            if (body.name == name) {
                return session.GetBodyBoundingBox(body.id).value;
            }
        }
        ADD_FAILURE() << name;
        return {};
    }

    /// Clicks Update Board and gives the list of changes.
    std::vector<std::string> Update(bool accept = true) {
        std::vector<std::string> rows;
        QTimer wait; // The dialogs of the file and of KiCad's progress can come first.
        QObject::connect(&wait, &QTimer::timeout, [&]() {
            auto* dialog = QApplication::activeModalWidget();
            if (!dialog || dialog->objectName() != QStringLiteral("boardChanges")) {
                return;
            }
            wait.stop();
            const auto* list = dialog->findChild<QTreeWidget*>(QStringLiteral("boardChangeList"));
            for (int i = 0; i < list->topLevelItemCount(); ++i) {
                rows.push_back((list->topLevelItem(i)->text(0) + QStringLiteral(": ") + list->topLevelItem(i)->text(1)).toStdString());
            }
            if (accept) {
                dialog->findChild<QPushButton*>(QStringLiteral("updateBoard"))->click();
            } else {
                static_cast<QDialog*>(dialog)->reject();
            }
        });
        wait.start(10);
        Click(QStringLiteral("updateBoardButton"));
        return rows;
    }

    QByteArray path_ = qgetenv("PATH");
    QByteArray toolchains_ = qgetenv("SPARK3D_TOOLCHAINS_DIR");
};

TEST_F(DesktopBoardUpdateTest, ChangesFromKicadComeInAndCanBeUndone) {
    MakeBoard(TestBoard(), {{"J1", {-10, 0, 1.2}}, {"R1", {4, -6, -1}}});
    ASSERT_TRUE(workspace.OpenFile(Board())) << Error();
    ASSERT_EQ(Names(), (std::vector<std::string>{"Board", "J1 (Power \"in\")", "R1 (10k)"}));

    // Work on top of the board: a rounded edge, which must survive.
    const auto board = session.ListBodies().front();
    const auto rounded = session.FilletEdges(board.id, {session.ListEdges(board.id).front().id}, 0.5);
    ASSERT_TRUE(rounded.ok) << rounded.error;
    workspace.RefreshFromDocument();
    const double volume = session.GetBodyVolume(board.id).value;
    const QString file = folder.filePath(QStringLiteral("device.SPARK"));
    SaveAs(file);
    const auto saved = spark3d::document::LoadDocument(std::filesystem::path(file.toStdU16String()));
    ASSERT_TRUE(saved) << saved.error;
    EXPECT_EQ(saved.value.records.at("circuitBoard").find(folder.path().toStdString()), std::string::npos) << "Names a folder of this computer";

    // Nothing to do yet.
    Click(QStringLiteral("updateBoardButton"));
    EXPECT_EQ(Error(), "");
    EXPECT_FALSE(workspace.IsModified());

    // R1 moves and gets another value, J1 goes, and R2 is new.
    std::string text = TestBoard();
    text.replace(text.find("(at 125 65)"), 11, "(at 128 65)");
    text.replace(text.find("\"10k\""), 5, "\"22k\"");
    text.replace(text.find("\"J1\""), 4, "\"R2\"");
    MakeBoard(text, {{"R1", {7, -6, -1}}, {"R2", {-10, 0, 1.2}}});
    ASSERT_TRUE(workspace.OpenFile(file)) << Error();
    EXPECT_EQ(Update(false).size(), 4u);
    EXPECT_FALSE(workspace.IsModified());
    EXPECT_EQ(Update(), (std::vector<std::string>{"J1: Removed", "R1: Value: 22k instead of 10k", "R1: Moved by 3 mm",
                                                 "R2: New, Power \"in\""}));
    EXPECT_EQ(Error(), "");
    EXPECT_EQ(Names(), (std::vector<std::string>{"Board", "R1 (22k)", "R2 (Power \"in\")"}));
    EXPECT_NEAR(BoxOf("R1 (22k)").min.x, 7, 1e-5);
    EXPECT_NEAR(session.GetBodyVolume(board.id).value, volume, 1e-6);
    EXPECT_TRUE(workspace.IsModified());

    Run("edit.undo");
    EXPECT_EQ(Names(), (std::vector<std::string>{"Board", "J1 (Power \"in\")", "R1 (10k)"}));
    SaveAs(file);
    EXPECT_NE(DeviceIn(file).find("\"J1\""), std::string::npos) << "The connections belong to the undone step";
    Run("edit.redo");
    SaveAs(file);
    EXPECT_EQ(DeviceIn(file).find("\"J1\""), std::string::npos);
    Click(QStringLiteral("updateBoardButton"));
    EXPECT_FALSE(workspace.IsModified()) << "The board is up to date";
}

TEST_F(DesktopBoardUpdateTest, DeletedShapesStayAwayAndMissingBoardsAreAskedFor) {
    MakeBoard(TestBoard(), {{"J1", {-10, 0, 1.2}}, {"R1", {4, -6, -1}}});
    ASSERT_TRUE(workspace.OpenFile(Board())) << Error();
    const auto features = session.ListFeatures();
    ASSERT_TRUE(session.RemoveFeature(features[1].id).ok);
    workspace.RefreshFromDocument();
    const QString file = folder.filePath(QStringLiteral("device.SPARK"));
    SaveAs(file);

    // Only the 3D model of R1 changes, and the board is called differently now.
    MakeBoard(TestBoard(), {{"J1", {-10, 0, 1.2}}, {"R1", {4, -6, -1}, 3.0}});
    const QString moved = folder.filePath(QStringLiteral("tester2.kicad_pcb"));
    ASSERT_TRUE(QFile::rename(Board(), moved));
    ASSERT_TRUE(QFile::rename(folder.filePath(QStringLiteral("tester.step")), folder.filePath(QStringLiteral("tester2.step"))));
    PickFile(moved);
    EXPECT_EQ(Update(), (std::vector<std::string>{"R1: Other 3D shape"}));
    EXPECT_EQ(Names(), (std::vector<std::string>{"Board", "R1 (10k)"}));
    EXPECT_NEAR(BoxOf("R1 (10k)").max.x, 7, 1e-5);
}

TEST_F(DesktopBoardUpdateTest, ABoardOnAnotherComputerNeedsAYesInAnUnsavedDocumentToo) {
    MakeBoard(TestBoard(), {{"J1", {-10, 0, 1.2}}, {"R1", {4, -6, -1}}});
    ASSERT_TRUE(workspace.OpenFile(Board())) << Error();
    std::string record = session.Record("circuitBoard");
    const auto at = record.find(Board().toStdString());
    ASSERT_NE(at, std::string::npos) << record;
    ASSERT_TRUE(session.SetRecord("circuitBoard", record.replace(at, Board().size(), "//server/boards/tester.kicad_pcb")).ok);
    emit workspace.DocumentMutated();

    std::vector<std::string> asked;
    spark3d::document::SetServerQuestion([&asked](const std::string& server) {
        asked.push_back(server);
        return false;
    });
    QTimer::singleShot(0, []() { // The question where the board is
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        ASSERT_NE(dialog, nullptr);
        dialog->reject();
    });
    EXPECT_TRUE(Update().empty());
    spark3d::document::SetServerQuestion({});
    EXPECT_EQ(asked, std::vector<std::string>{"server"});
}

TEST_F(DesktopBoardUpdateTest, OtherDocumentsCannotBeUpdated) {
    AddBox(5, 5, 5);
    Click(QStringLiteral("updateBoardButton"));
    EXPECT_NE(Error().find("not a circuit board"), std::string::npos) << Error();
}
#endif

} // namespace
