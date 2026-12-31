#include "aircraft_dialogs.hpp"
#include "desktop_test_fixture.hpp"
#include "flight_player.hpp"

#include "spark3d/document/browser_notes.hpp"
#include "spark3d/document/length_unit.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QLineEdit>
#include <QListWidget>
#include <QSlider>
#include <QTabWidget>
#include <QTableWidget>
#include <QTextBrowser>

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

TEST_F(DesktopAircraftTest, DroneIsAnalyzed) {
    OpenDesign(QStringLiteral("OpenFrame"));
    ClickAndUse(QStringLiteral("analyzeAircraftButton"), [](QDialog& dialog) {
        EXPECT_TRUE(Figure(dialog, QStringLiteral("Hovers for")).endsWith(QStringLiteral(" min")));
        EXPECT_FALSE(Figure(dialog, QStringLiteral("Can carry")).isEmpty());
        auto* choice = dialog.findChild<QComboBox*>(QStringLiteral("aircraftGraphChoice"));
        ASSERT_EQ(choice->count(), 2);
        choice->setCurrentIndex(1);
        dialog.grab();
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
