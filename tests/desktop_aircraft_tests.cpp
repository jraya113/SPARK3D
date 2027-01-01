#include "aircraft_analysis.hpp"
#include "aircraft_dialogs.hpp"
#include "desktop_test_fixture.hpp"
#include "flight_player.hpp"

#include "spark3d/aircraft/stall.hpp"
#include "spark3d/document/browser_notes.hpp"
#include "spark3d/document/length_unit.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QLineEdit>
#include <QListWidget>
#include <QRegularExpression>
#include <QSlider>
#include <QTabWidget>
#include <QTableWidget>
#include <QTextBrowser>

#include <numbers>

namespace {

using spark3d::viewport::ViewportWidget;

#ifdef SPARK3D_AERODYNAMICS_PROGRAM
#define SPARK3D_HAS_AIRFLOW_TESTS
#else
#define SPARK3D_AERODYNAMICS_PROGRAM ""
#endif

class DesktopAircraftTest : public DesktopWorkspaceTest {
protected:
    DesktopAircraftTest() { workspace.SetAircraftFiles(SPARK3D_DESIGNS_FOLDER, SPARK3D_AERODYNAMICS_PROGRAM); }

    void OpenDesign(const QString& name) {
        ClickAndUse(QStringLiteral("openAircraftButton"), [&](QDialog& dialog) {
            auto* list = dialog.findChild<QListWidget*>(QStringLiteral("designList"));
            ASSERT_NE(list, nullptr);
            EXPECT_EQ(list->count(), 5);
            const auto found = list->findItems(name, Qt::MatchStartsWith);
            ASSERT_EQ(found.size(), 1);
            list->setCurrentItem(found.front());
            details = dialog.findChild<QTextBrowser*>(QStringLiteral("designDetails"))->toPlainText().toStdString();
            dialog.accept();
        });
        EXPECT_TRUE(Error().empty()) << Error();
    }

    static QString Figure(const QDialog& dialog, const QString& name) {
        const auto* table = dialog.findChild<QTableWidget*>(QStringLiteral("aircraftFigures"));
        for (int row = 0; row < table->rowCount(); ++row) {
            if (table->item(row, 0)->text() == name) {
                return table->item(row, 1)->text();
            }
        }
        ADD_FAILURE() << "There is no " << name.toStdString();
        return {};
    }

    std::string details;
};

TEST_F(DesktopAircraftTest, DesignOpensWithItsAuthorAndStaysInTheDocument) {
    Click(QStringLiteral("analyzeAircraftButton"));
    EXPECT_NE(Error().find("not an aircraft"), std::string::npos) << Error();
    OpenDesign(QStringLiteral("Apex"));
    EXPECT_NE(details.find("w0rxbend"), std::string::npos) << details;
    EXPECT_NE(details.find("CERN-OHL-S-2.0"), std::string::npos) << details;
    EXPECT_GT(session.ListBodies().size(), 3U);
    EXPECT_FALSE(workspace.IsModified());

    ClickAndUse(QStringLiteral("aircraftDataButton"), [](QDialog& dialog) {
        auto* masses = dialog.findChild<QTableWidget*>(QStringLiteral("aircraftMasses"));
        const auto* sum = dialog.findChild<QLabel*>(QStringLiteral("massSum"));
        const QString before = sum->text();
        const int rows = masses->rowCount();
        EXPECT_GE(masses->columnWidth(0), 120); // Room for the names at the size in which it opens
        dialog.findChild<QPushButton*>(QStringLiteral("addMass"))->click();
        ASSERT_EQ(masses->rowCount(), rows + 1);
        qobject_cast<QDoubleSpinBox*>(masses->cellWidget(rows, 1))->setValue(180.0);
        qobject_cast<QDoubleSpinBox*>(masses->cellWidget(rows, 2))->setValue(50.0);
        EXPECT_NE(sum->text(), before);
        dialog.findChild<QSpinBox*>(QStringLiteral("batteryCells"))->setValue(4);
        dialog.accept();
    });
    EXPECT_TRUE(workspace.IsModified());

    const QString path = folder.filePath(QStringLiteral("drone.SPARK"));
    QTimer::singleShot(0, [&]() {
        auto* save = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
        ASSERT_NE(save, nullptr);
        NameFile(*save, path);
        static_cast<QDialog*>(save)->accept();
    });
    Run("file.save");
    EXPECT_FALSE(workspace.IsModified()) << Error();
    Run("file.new");
    Click(QStringLiteral("aircraftDataButton"));
    EXPECT_NE(Error().find("not an aircraft"), std::string::npos) << Error();
    ASSERT_TRUE(workspace.OpenFile(path)) << Error();
    ClickAndUse(QStringLiteral("aircraftDataButton"), [](QDialog& dialog) {
        EXPECT_TRUE(dialog.findChild<QLabel*>(QStringLiteral("aircraftCredit"))->text().contains(QStringLiteral("w0rxbend")));
        EXPECT_EQ(dialog.findChild<QSpinBox*>(QStringLiteral("batteryCells"))->value(), 4);
        auto* masses = dialog.findChild<QTableWidget*>(QStringLiteral("aircraftMasses"));
        masses->setCurrentCell(masses->rowCount() - 1, 0);
        EXPECT_EQ(qobject_cast<QDoubleSpinBox*>(masses->cellWidget(masses->rowCount() - 1, 1))->value(), 180.0);
        while (masses->rowCount() > 0) {
            masses->setCurrentCell(0, 0);
            dialog.findChild<QPushButton*>(QStringLiteral("removeMass"))->click();
        }
        dialog.accept(); // Refused: nothing weighs anything
        EXPECT_TRUE(dialog.isVisible());
        EXPECT_FALSE(dialog.findChild<QLabel*>(QStringLiteral("aircraftMessage"))->text().isEmpty());
        dialog.reject();
    });
    EXPECT_FALSE(workspace.IsModified());
}

TEST_F(DesktopAircraftTest, TheDriveComesFromTheLibrary) {
    OpenDesign(QStringLiteral("OpenFrame"));
    ClickAndUse(QStringLiteral("aircraftDataButton"), [](QDialog& dialog) {
        const auto number = [&](const char* name) { return dialog.findChild<QDoubleSpinBox*>(QLatin1String(name)); };
        const auto choose = [&](const char* name, const char* part) {
            auto* choice = dialog.findChild<QComboBox*>(QLatin1String(name));
            const int at = choice->findText(QLatin1String(part));
            EXPECT_GT(at, 0) << part;
            choice->setCurrentIndex(at);
            return choice;
        };
        const auto weight = [&](const char* part) {
            const auto* masses = dialog.findChild<QTableWidget*>(QStringLiteral("aircraftMasses"));
            for (int row = 0; row < masses->rowCount(); ++row) {
                if (masses->item(row, 0)->text() == QLatin1String(part)) {
                    return qobject_cast<QDoubleSpinBox*>(masses->cellWidget(row, 1))->value();
                }
            }
            return 0.0;
        };
        const auto* battery = choose("libraryBattery", "Tattu R-Line V6 1300mAh 6S 160C");
        EXPECT_EQ(dialog.findChild<QSpinBox*>(QStringLiteral("batteryCells"))->value(), 6);
        EXPECT_EQ(number("batteryCapacity")->value(), 1300.0);
        EXPECT_EQ(weight("Battery"), 203.0);
        EXPECT_GT(battery->currentIndex(), 0) << "Filling in values is not typing them.";

        choose("libraryBattery", "Molicel INR-21700-P45B");
        EXPECT_EQ(weight("Battery"), 420.0);
        dialog.findChild<QSpinBox*>(QStringLiteral("batteryCells"))->setValue(4);
        EXPECT_EQ(weight("Battery"), 280.0) << "Bare cells become a pack of as many as are set.";
        EXPECT_EQ(number("batteryResistance")->value(), 60.0);

        const double before = weight("Motor and propeller");
        const double noLoad = number("motorNoLoad")->value();
        auto* motor = choose("libraryMotor", "iFlight XING2 2207 1855KV");
        EXPECT_EQ(number("motorKv")->value(), 1855.0);
        EXPECT_EQ(number("motorResistance")->value(), 50.0);
        EXPECT_EQ(number("motorNoLoad")->value(), noLoad);
        EXPECT_TRUE(dialog.findChild<QLabel*>(QStringLiteral("libraryMotorNote"))->text().contains(QStringLiteral("current without load")));
        EXPECT_EQ(weight("Motor and propeller"), before);
        choose("libraryPropeller", "Gemfan Hurricane 51433");
        EXPECT_NEAR(number("propellerPitch")->value(), 110.0, 0.1);
        EXPECT_EQ(dialog.findChild<QSpinBox*>(QStringLiteral("propellerBlades"))->value(), 3);
        EXPECT_NEAR(weight("Motor and propeller"), 35.4, 0.01);

        EXPECT_FALSE(dialog.findChild<QLabel*>(QStringLiteral("libraryMotorNote"))->text().contains(QStringLiteral("once motor and propeller")));
        QApplication::processEvents();
        for (const auto* note : dialog.findChildren<QLabel*>(QRegularExpression(QStringLiteral("^library.*Note$")))) {
            EXPECT_GE(note->height(), note->heightForWidth(note->width())) << note->text().toStdString();
        }
        EXPECT_LT(number("batteryCapacity")->geometry().bottom(), number("batteryResistance")->geometry().top() - number("batteryCapacity")->height())
            << "The rows are squeezed.";
        if (const QString to = qEnvironmentVariable("SPARK3D_SHOTS"); !to.isEmpty()) {
            dialog.grab().save(to + QStringLiteral("/aircraft-data.png"));
        }
        number("motorNoLoad")->setValue(1.3);
        EXPECT_EQ(motor->currentIndex(), 0) << "A typed value is no longer that of the library.";
        EXPECT_EQ(number("motorKv")->value(), 1855.0);
        dialog.accept();
        EXPECT_FALSE(dialog.isVisible()) << dialog.findChild<QLabel*>(QStringLiteral("aircraftMessage"))->text().toStdString();
    });
    EXPECT_TRUE(Error().empty()) << Error();
}

TEST_F(DesktopAircraftTest, DroneIsAnalyzed) {
    OpenDesign(QStringLiteral("OpenFrame"));
    ClickAndUse(QStringLiteral("analyzeAircraftButton"), [this](QDialog& dialog) {
        EXPECT_TRUE(Figure(dialog, QStringLiteral("Hovers for")).endsWith(QStringLiteral(" min")));
        EXPECT_FALSE(Figure(dialog, QStringLiteral("Can carry")).isEmpty());
        auto* choice = dialog.findChild<QComboBox*>(QStringLiteral("aircraftGraphChoice"));
        ASSERT_EQ(choice->count(), 2);
        choice->setCurrentIndex(1);
        dialog.grab();
        EXPECT_TRUE(Figure(dialog, QStringLiteral("Usable part of the battery")).contains(QStringLiteral("LiPo")));
        EXPECT_TRUE(Figure(dialog, QStringLiteral("Camera and electronics")).endsWith(QStringLiteral(" W")));
        const QString file = folder.filePath(QStringLiteral("analysis.csv"));
        PickFile(file);
        dialog.findChild<QPushButton*>(QStringLiteral("aircraftExport"))->click();
        QFile saved(file);
        ASSERT_TRUE(saved.open(QIODevice::ReadOnly));
        const QString text = QString::fromUtf8(saved.readAll());
        EXPECT_TRUE(text.contains(QStringLiteral("\"Hovers for\",")));
        EXPECT_TRUE(text.contains(QStringLiteral("\"Throttle with extra weight\"")));
        EXPECT_GT(text.count(QLatin1Char('\n')), 20);
        dialog.reject();
    });
}

TEST_F(DesktopAircraftTest, AirplaneFiguresFitTheWindow) {
    namespace aircraft = spark3d::aircraft;
    const auto designs = aircraft::ReadDesigns(SPARK3D_DESIGNS_FOLDER).value;
    const auto found = std::ranges::find(designs, std::string("trainer"), &aircraft::ReadyDesign::id);
    ASSERT_NE(found, designs.end());
    auto design = *found;
    auto& airplane = design.airplane->airplane;
    const auto wing = aircraft::MeasureWing(design.airplane->shape.wings.front()).value;
    airplane.air = {};
    airplane.air.areaMm2 = wing.areaMm2;
    airplane.air.spanMm = wing.spanMm;
    airplane.air.chordMm = wing.meanChordMm;
    airplane.air.centerOfGravity = airplane.centerOfGravity;
    for (double angle = -2.0; angle <= 7.0; angle += 3.0) { // Values of a usual trainer
        const double radians = angle * std::numbers::pi / 180.0;
        aircraft::AeroPoint p;
        p.angleDeg = angle;
        p.lift = 0.25 + 5.0 * radians;
        p.inducedDrag = 0.05 * p.lift * p.lift;
        p.drag = 0.02 + p.inducedDrag;
        p.pitch = 0.05 - 0.6 * radians;
        p.liftByAngle = 5.0;
        p.pitchByAngle = -0.6;
        p.controls = {{"elevator", 0.3, 0, 0, -1.0, 0}};
        airplane.air.points.push_back(p);
    }
    const auto report = spark3d::ui::desktop::Analyze(design);
    ASSERT_TRUE(report) << report.error;
    spark3d::ui::desktop::AnalysisDialog dialog(QStringLiteral("Trainer"), report.value, &workspace);
    dialog.show();
    QApplication::processEvents();
    const auto stall = aircraft::EstimateStall(design.airplane->shape.wings.front(), airplane.massKg);
    EXPECT_EQ(Figure(dialog, QStringLiteral("Stall speed, estimated")), QLocale().toString(stall.value.speedMs, 'f', 1) + QStringLiteral(" m/s"));
    const QString center = Figure(dialog, QStringLiteral("Center of gravity behind the front of the mean wing chord"));
    EXPECT_GT(center.section(QLatin1Char('%'), 0, 0).trimmed().toInt(), 15) << center.toStdString();
    EXPECT_LT(center.section(QLatin1Char('%'), 0, 0).trimmed().toInt(), 50) << center.toStdString();
    const auto* table = dialog.findChild<QTableWidget*>(QStringLiteral("aircraftFigures"));
    for (int row = 0; row < table->rowCount(); ++row) {
        const QString text = table->item(row, 1)->text();
        const QRect room(0, 0, table->columnWidth(1) - 6, 1000);
        EXPECT_LE(table->fontMetrics().boundingRect(room, Qt::TextWordWrap, text).height(), table->rowHeight(row)) << text.toStdString();
    }
}

TEST_F(DesktopAircraftTest, PropellerAndBatteryAreChosenByTheirNames) {
    ClickAndUse(QStringLiteral("newDroneButton"), [](QDialog& dialog) {
        const auto* name = dialog.findChild<QLabel*>(QStringLiteral("propellerName"));
        auto* diameter = dialog.findChild<QDoubleSpinBox*>(QStringLiteral("propellerDiameter"));
        auto* pitch = dialog.findChild<QDoubleSpinBox*>(QStringLiteral("propellerPitch"));
        const double ratio = pitch->value() / diameter->value();
        diameter->setValue(177.8);
        EXPECT_NEAR(pitch->value(), ratio * 177.8, 0.01);
        pitch->setValue(88.9);
        dialog.findChild<QComboBox*>(QStringLiteral("propellerBlades"))->setCurrentText(QStringLiteral("3"));
        EXPECT_TRUE(name->text().contains(QStringLiteral("7×%1×3").arg(QLocale().toString(3.5)))) << name->text().toStdString();
        diameter->setValue(180.0);
        EXPECT_EQ(pitch->value(), 88.9) << "a typed pitch stays";
        dialog.findChild<QComboBox*>(QStringLiteral("batteryType"))->setCurrentText(QStringLiteral("Li-ion"));
        dialog.accept();
    });
    EXPECT_TRUE(Error().empty()) << Error();
    EXPECT_EQ(session.ListBodies().size(), 10U);
    ClickAndUse(QStringLiteral("aircraftDataButton"), [](QDialog& dialog) {
        const auto value = [&](const char* name) { return dialog.findChild<QDoubleSpinBox*>(QLatin1String(name))->value(); };
        auto* type = dialog.findChild<QComboBox*>(QStringLiteral("batteryType"));
        EXPECT_EQ(type->currentText(), QStringLiteral("Li-ion"));
        EXPECT_EQ(value("propellerPitch"), 88.9);
        EXPECT_EQ(dialog.findChild<QSpinBox*>(QStringLiteral("propellerBlades"))->value(), 3);
        EXPECT_EQ(value("batteryUsable"), 90.0);
        const double resistance = value("batteryResistance");
        type->setCurrentText(QStringLiteral("LiPo"));
        EXPECT_EQ(value("cellVoltage"), 3.7);
        EXPECT_EQ(value("batteryUsable"), 80.0);
        EXPECT_LT(value("batteryResistance"), 0.5 * resistance);
        dialog.findChild<QDoubleSpinBox*>(QStringLiteral("otherPower"))->setValue(12.0);
        dialog.accept();
    });
    EXPECT_TRUE(Error().empty()) << Error();
    ClickAndUse(QStringLiteral("aircraftDataButton"), [](QDialog& dialog) {
        EXPECT_EQ(dialog.findChild<QDoubleSpinBox*>(QStringLiteral("otherPower"))->value(), 12.0);
        EXPECT_EQ(dialog.findChild<QComboBox*>(QStringLiteral("batteryType"))->currentText(), QStringLiteral("LiPo"));
        dialog.reject();
    });
}

TEST_F(DesktopAircraftTest, FlightMovesTheModelAndPutsItBack) {
    auto* view = new ViewportWidget;
    QObject::connect(&workspace, &DesktopWorkspace::DocumentMutated, &workspace, [&]() { view->SyncDocument(session); });
    workspace.AttachViewport(view);
    view->hide(); // Drawing it needs OpenGL, which these tests do without.
    OpenDesign(QStringLiteral("Apex"));
    const auto before = view->CaptureCameraState();
    const auto tabs = workspace.findChild<QTabWidget*>(QStringLiteral("InventorRibbon"));
    for (int i = 0; i < tabs->count(); ++i) {
        if (tabs->tabText(i) == QStringLiteral("Aircraft")) {
            tabs->setCurrentIndex(i);
        }
    }
    const auto fly = [&]() {
        ClickAndAccept(QStringLiteral("flyAircraftButton"),
                       {{QStringLiteral("maneuver"), 0.0}, {QStringLiteral("flightHeight"), 6.0}, {QStringLiteral("windSpeed"), 2.0}});
    };
    fly();
    EXPECT_TRUE(Error().empty()) << Error();
    auto* player = workspace.findChild<spark3d::ui::desktop::FlightPlayer*>();
    ASSERT_NE(player, nullptr);
    EXPECT_TRUE(player->IsShown());
    EXPECT_TRUE(view->HasResult());
    auto* slider = player->findChild<QSlider*>(QStringLiteral("flightTime"));
    player->findChild<QToolButton*>(QStringLiteral("playFlight"))->click(); // Pause
    slider->setValue(slider->maximum() / 2);
    const auto during = view->CaptureCameraState();
    EXPECT_GT(during.focalPoint[2] - before.focalPoint[2], 4000.0); // It follows the drone
    auto* choice = player->findChild<QComboBox*>(QStringLiteral("flightGraphChoice"));
    ASSERT_EQ(choice->count(), 6);
    for (int i = 0; i < choice->count(); ++i) {
        choice->setCurrentIndex(i);
        player->grab();
    }
    auto* camera = player->findChild<QComboBox*>(QStringLiteral("flightView"));
    camera->setCurrentIndex(1);
    EXPECT_NE(view->CaptureCameraState(), during);
    camera->setCurrentIndex(0);
    player->findChild<QToolButton*>(QStringLiteral("closeFlight"))->click();
    EXPECT_FALSE(player->IsShown());
    EXPECT_FALSE(view->HasResult());
    EXPECT_EQ(view->CaptureCameraState(), before);

    fly();
    EXPECT_TRUE(player->IsShown());
    tabs->setCurrentIndex(0); // Another tab ends the flight
    EXPECT_FALSE(player->IsShown());
    EXPECT_FALSE(view->HasResult());
    workspace.ReleaseViewport();
}

TEST_F(DesktopAircraftTest, OwnDroneIsMadeAndMadeAgainWithOtherNumbers) {
    ClickAndUse(QStringLiteral("newDroneButton"), [](QDialog& dialog) {
        auto* propeller = dialog.findChild<QDoubleSpinBox*>(QStringLiteral("propellerDiameter"));
        const auto* note = dialog.findChild<QLabel*>(QStringLiteral("aircraftNote"));
        const QString before = note->text();
        EXPECT_TRUE(before.contains(QStringLiteral("hovers for"))) << before.toStdString();
        propeller->setValue(500.0);
        EXPECT_TRUE(note->text().contains(QStringLiteral("touch each other"))) << note->text().toStdString();
        dialog.accept(); // Refused
        EXPECT_FALSE(dialog.findChild<QLabel*>(QStringLiteral("panelMessage"))->text().isEmpty());
        propeller->setValue(200.0);
        EXPECT_NE(note->text(), before);
        dialog.findChild<QLineEdit*>(QStringLiteral("aircraftName"))->setText(QStringLiteral("Camera drone"));
        dialog.accept();
    });
    EXPECT_TRUE(Error().empty()) << Error();
    EXPECT_EQ(session.ListBodies().size(), 10U); // Frame, battery, motors and propellers
    EXPECT_TRUE(title.starts_with("Camera drone")) << title;
    const auto notes = spark3d::document::ReadBrowserNotes(session);
    EXPECT_EQ(notes.bodyNames.size(), 10U) << "the bodies are called as what they are";
    const auto* ribbon = workspace.findChild<QTabWidget*>(QStringLiteral("InventorRibbon"));
    EXPECT_EQ(ribbon->tabText(ribbon->currentIndex()), QStringLiteral("Aircraft"));
    EXPECT_TRUE(workspace.IsModified());
    ClickAndUse(QStringLiteral("aircraftDataButton"), [](QDialog& dialog) {
        EXPECT_EQ(dialog.findChild<QLabel*>(QStringLiteral("aircraftCredit"))->text(), QStringLiteral("Camera drone"));
        dialog.reject();
    });
    const QString path = folder.filePath(QStringLiteral("own.SPARK"));
    QTimer::singleShot(0, [&]() {
        auto* save = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
        ASSERT_NE(save, nullptr);
        NameFile(*save, path);
        static_cast<QDialog*>(save)->accept();
    });
    Run("file.save");
    ClickAndUse(QStringLiteral("newDroneButton"), [](QDialog& dialog) {
        EXPECT_EQ(dialog.findChild<QLineEdit*>(QStringLiteral("aircraftName"))->text(), QStringLiteral("Camera drone"));
        EXPECT_EQ(dialog.findChild<QDoubleSpinBox*>(QStringLiteral("propellerDiameter"))->value(), 200.0);
        dialog.findChild<QComboBox*>(QStringLiteral("motorCount"))->setCurrentIndex(1);
        dialog.accept();
    });
    EXPECT_TRUE(Error().empty()) << Error();
    EXPECT_EQ(session.ListBodies().size(), 14U);
}

TEST_F(DesktopAircraftTest, ANewDroneKeepsTheUnitOfTheDocumentBefore) {
    ASSERT_TRUE(spark3d::document::SetUnit(session, spark3d::document::LengthUnit::Inch).ok);
    ClickAndUse(QStringLiteral("newDroneButton"), [](QDialog& dialog) { dialog.accept(); });
    EXPECT_TRUE(Error().empty()) << Error();
    EXPECT_EQ(session.ListBodies().size(), 10U);
    EXPECT_EQ(spark3d::document::UnitOf(session), spark3d::document::LengthUnit::Inch);
}

TEST_F(DesktopAircraftTest, OwnAirplaneIsMade) {
    ClickAndUse(QStringLiteral("newAirplaneButton"), [](QDialog& dialog) {
        const auto* note = dialog.findChild<QLabel*>(QStringLiteral("aircraftNote"));
        EXPECT_TRUE(note->text().contains(QStringLiteral("flies at"))) << note->text().toStdString();
        auto* airfoil = dialog.findChild<QLineEdit*>(QStringLiteral("wingAirfoil"));
        airfoil->setText(QStringLiteral("24"));
        dialog.accept(); // Refused
        EXPECT_FALSE(dialog.findChild<QLabel*>(QStringLiteral("panelMessage"))->text().isEmpty());
        airfoil->setText(QStringLiteral("4412"));
        dialog.findChild<QDoubleSpinBox*>(QStringLiteral("batteryCapacity"))->setValue(300.0);
        EXPECT_TRUE(note->text().contains(QStringLiteral("in the nose"))) << note->text().toStdString();
        dialog.accept();
    });
    EXPECT_TRUE(Error().empty()) << Error();
    EXPECT_EQ(session.ListBodies().size(), 4U);
}

#ifdef SPARK3D_HAS_AIRFLOW_TESTS
TEST_F(DesktopAircraftTest, AirplaneIsAnalyzedOnceAndRefusesATightCircle) {
    OpenDesign(QStringLiteral("Trainer"));
    EXPECT_EQ(session.ListBodies().size(), 4U);
    // The dialog opens after the calculation, so this waits for it.
    bool seen = false;
    QTimer poll;
    QObject::connect(&poll, &QTimer::timeout, &poll, [&]() {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        if (dialog && dialog->objectName() == QStringLiteral("analysisDialog")) {
            seen = true;
            poll.stop();
            EXPECT_TRUE(Figure(*dialog, QStringLiteral("Best glide")).contains(QStringLiteral("m/s")));
            EXPECT_EQ(dialog->findChild<QComboBox*>(QStringLiteral("aircraftGraphChoice"))->count(), 3);
            dialog->grab();
            dialog->reject();
        }
    });
    poll.start(20);
    Click(QStringLiteral("analyzeAircraftButton"));
    EXPECT_TRUE(seen) << Error();
    ClickAndAccept(QStringLiteral("flyAircraftButton"), {{QStringLiteral("maneuver"), 1.0}, {QStringLiteral("flightSize"), 10.0}});
    EXPECT_NE(Error().find("at least"), std::string::npos) << Error();
}
#endif

} // namespace
