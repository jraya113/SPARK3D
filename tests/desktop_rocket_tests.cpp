#include "desktop_test_fixture.hpp"
#include "motor_site.hpp"
#include "openrocket_test_design.hpp"
#include "rocket_panel.hpp"
#include "spark3d/document/length_unit.hpp"
#include "spark3d/document/rocket_parts.hpp"
#include "spark3d/materials/material_library.hpp"
#include "spark3d/rocketry/motor.hpp"
#include "spark3d/rocketry/parts_catalog.hpp"

#include <QDialogButtonBox>
#include <QDockWidget>
#include <QInputDialog>
#include <QLineEdit>
#include <QMessageBox>
#include <QRegularExpression>
#include <QSlider>
#include <QSpinBox>
#include <QTabWidget>
#include <QTableWidget>
#include <QTimer>
#include <QTreeWidget>

#include <cmath>

#ifdef SPARK3D_HAS_SIMULATION
#include "spark3d/simulation/run_study.hpp"
#endif
#ifdef SPARK3D_HAS_ROCKET_FLIGHT
#include "landing_map.hpp"
#endif
#ifdef SPARK3D_HAS_AIRCRAFT
#include "flight_player.hpp"
#include "spark3d/viewport/viewport_widget.hpp"
#endif

namespace {

constexpr const char* kTestMotor =
    "; made for this test\nT10 18 70 3-5-7 0.012 0.024 Test\n 0.1 14\n 0.5 6\n 1.8 5\n 1.9 0\n";

class DesktopRocketTest : public DesktopWorkspaceTest {
protected:
    QString Shown(const char* name) {
        auto* label = workspace.findChild<QLabel*>(QLatin1String(name));
        return label ? label->text() : QStringLiteral("no such label");
    }
    double Value(const char* name) { return Shown(name).section(QLatin1Char(' '), 0, 0).toDouble(); }

    QString WriteMotors(const QString& name, const QByteArray& text) {
        const QString path = folder.filePath(name);
        QFile file(path);
        EXPECT_TRUE(file.open(QIODevice::WriteOnly));
        file.write(text);
        return path;
    }
    void ReadMotor(const QString& path) {
        PickFile(path);
        workspace.findChild<QPushButton*>("readMotorButton")->click();
    }
    void BuildRocket() {
        ClickAndAccept("noseConeButton");
        ClickAndAccept("bodyTubeButton");
        ClickAndAccept("rocketFinsButton");
        ClickAndAccept("motorMountButton");
        ClickAndAccept("launchLugButton");
        ClickAndAccept("rocketLoadButton");
    }
};

TEST_F(DesktopRocketTest, PartsJoinTheRocketWithoutPicking) {
    BuildRocket();
    ExpectAdded(FeatureType::RocketLoad, 6);
    const auto rockets = spark3d::document::RocketsOf(session.ListFeatures());
    ASSERT_EQ(rockets.size(), 1U);
    EXPECT_EQ(rockets[0].featureIds.size(), 6U);
    EXPECT_TRUE(rockets[0].design.Problems().empty());
    for (const auto& f : session.ListFeatures()) {
        EXPECT_NE(Row(f.name), nullptr) << f.name;
    }
}

TEST_F(DesktopRocketTest, OpensAnOpenRocketDesignAndListsWhatDiffers) {
    const auto text = std::string(spark3d::test::kOpenRocketDesign);
    const QString path = WriteMotors(QStringLiteral("design.ork"), QByteArray::fromStdString(text));
    ASSERT_TRUE(workspace.OpenFile(path)) << Error();
    EXPECT_EQ(spark3d::document::RocketsOf(session.ListFeatures()).size(), 1U);
    EXPECT_FALSE(workspace.IsModified());
    const auto* box = workspace.findChild<QMessageBox*>("rocketDifferences");
    ASSERT_NE(box, nullptr); // Its motor is made up, so SPARK3D has none.
    EXPECT_TRUE(box->informativeText().contains(QStringLiteral("Test Works T10"))) << box->informativeText().toStdString();
    delete box;
}

TEST_F(DesktopRocketTest, PartsNeedANoseConeFirst) {
    Click("bodyTubeButton");
    EXPECT_NE(Error().find("nose cone"), std::string::npos) << Error();
    EXPECT_TRUE(session.ListFeatures().empty());
}

TEST_F(DesktopRocketTest, EditingAPartKeepsItsPlaceAndValues) {
    BuildRocket();
    const auto before = session.ListFeatures()[2];
    QTimer::singleShot(0, [&]() {
        auto* panel = OpenDialog();
        ASSERT_NE(panel, nullptr);
        Accept(*panel, {{"count", 4}});
    });
    emit Row(before.name)->treeWidget()->itemDoubleClicked(Row(before.name), 0);
    const auto after = session.ListFeatures()[2];
    EXPECT_EQ(after.toolBodyId, before.toolBodyId);
    EXPECT_DOUBLE_EQ(after.parameters.at("count"), 4.0);
    for (const auto& [name, value] : before.parameters) {
        if (name != "count") {
            EXPECT_DOUBLE_EQ(after.parameters.at(name), value) << name;
        }
    }
}

TEST_F(DesktopRocketTest, NoseAndFinPanelsShowOnlyWhatCounts) {
    ClickAndUse("noseConeButton", [&](QDialog& panel) {
        auto* number = panel.findChild<QDoubleSpinBox*>("shapeParameter");
        auto* kind = panel.findChild<QComboBox*>("type");
        EXPECT_TRUE(number->isVisibleTo(&panel));
        kind->setCurrentIndex(3);
        EXPECT_DOUBLE_EQ(number->value(), 0.5);
        kind->setCurrentIndex(0);
        EXPECT_FALSE(number->isVisibleTo(&panel));
        Accept(panel, {{"type", 1}});
    });
    ClickAndAccept("bodyTubeButton");
    ClickAndUse("rocketFinsButton", [&](QDialog& panel) {
        auto* sweep = panel.findChild<QDoubleSpinBox*>("sweep");
        EXPECT_TRUE(sweep->isVisibleTo(&panel));
        Accept(panel, {{"type", 1}});
        EXPECT_FALSE(sweep->isVisibleTo(&panel));
    });
    ExpectAdded(FeatureType::RocketFins, 3);
}

TEST_F(DesktopRocketTest, RailButtonsComeInTwoSizes) {
    ClickAndAccept("noseConeButton");
    ClickAndAccept("bodyTubeButton");
    ClickAndUse("railButtonsButton", [&](QDialog& panel) {
        auto* size = panel.findChild<QComboBox*>("size");
        auto* height = panel.findChild<QDoubleSpinBox*>("height");
        ASSERT_TRUE(size && height);
        EXPECT_EQ(size->currentIndex(), 0);
        size->setCurrentIndex(1);
        EXPECT_NEAR(height->value(), 14.35, 0.01);
        height->setValue(12.0);
        EXPECT_EQ(size->currentIndex(), 2);
        size->setCurrentIndex(1);
        Accept(panel);
        EXPECT_TRUE(panel.findChild<QDoubleSpinBox*>("spacing")->isVisibleTo(&panel));
    });
    ExpectAdded(FeatureType::RocketLug, 3);
    EXPECT_EQ(session.ListFeatures().back().parameters.at("kind"), 1.0);
    const auto design = spark3d::document::RocketsOf(session.ListFeatures()).front().design;
    ASSERT_EQ(design.buttons.size(), 2U);
    EXPECT_NEAR(design.buttons.front().outerRadius, 0.00635, 1e-6);
}

TEST_F(DesktopRocketTest, FreeFinsStartFromTheTrapezoidAndTakeCorners) {
    ClickAndAccept("noseConeButton");
    ClickAndAccept("bodyTubeButton");
    ClickAndUse("rocketFinsButton", [&](QDialog& panel) {
        auto* table = panel.findChild<QTableWidget*>("finCorners");
        auto* add = panel.findChild<QPushButton*>("addCorner");
        auto* remove = panel.findChild<QPushButton*>("removeCorner");
        ASSERT_TRUE(table && add && remove);
        EXPECT_FALSE(table->isVisibleTo(&panel));
        for (const auto& [name, value] : {std::pair{"rootChord", 50.0}, {"tipChord", 30.0}, {"sweep", 20.0}, {"span", 40.0}}) {
            panel.findChild<QDoubleSpinBox*>(QLatin1String(name))->setValue(value);
        }
        panel.findChild<QComboBox*>("type")->setCurrentIndex(2);
        EXPECT_TRUE(table->isVisibleTo(&panel));
        EXPECT_FALSE(panel.findChild<QDoubleSpinBox*>("span")->isVisibleTo(&panel));
        ASSERT_EQ(table->rowCount(), 4);
        EXPECT_FALSE(table->item(3, 1)->flags() & Qt::ItemIsEditable); // It stays on the tube.
        table->setCurrentCell(1, 0);
        add->click();
        ASSERT_EQ(table->rowCount(), 5);
        EXPECT_DOUBLE_EQ(table->item(2, 0)->data(Qt::EditRole).toDouble(), 35.0);
        table->item(2, 1)->setData(Qt::EditRole, 45.0);
        table->setCurrentCell(3, 0);
        EXPECT_TRUE(remove->isEnabled());
        remove->click();
        EXPECT_EQ(table->rowCount(), 4);
        table->setCurrentCell(0, 0);
        EXPECT_FALSE(remove->isEnabled());
        Accept(panel, {});
    });
    ExpectAdded(FeatureType::RocketFins, 3);
    const auto corners = session.ListFeatures().back().polygon;
    ASSERT_EQ(corners.size(), 4U);
    EXPECT_DOUBLE_EQ(corners[2].u, 35.0);
    EXPECT_DOUBLE_EQ(corners[2].v, 45.0);
    EXPECT_DOUBLE_EQ(corners[3].u, 50.0);
}

TEST_F(DesktopRocketTest, MotorSizeAndDiameterFollowEachOther) {
    ClickAndAccept("noseConeButton", {{"diameter", 60}});
    ClickAndAccept("bodyTubeButton");
    ClickAndUse("motorMountButton", [&](QDialog& panel) {
        auto* size = panel.findChild<QComboBox*>("motorSize");
        auto* inner = panel.findChild<QDoubleSpinBox*>("innerDiameter");
        EXPECT_EQ(size->currentText(), "18 mm");
        size->setCurrentIndex(size->findText("29 mm"));
        EXPECT_DOUBLE_EQ(inner->value(), 29.2);
        inner->setValue(33.0);
        EXPECT_EQ(size->currentText(), "Another size");
        EXPECT_DOUBLE_EQ(inner->value(), 33.0);
        Accept(panel);
    });
    ExpectAdded(FeatureType::RocketMotorMount, 3);
}

TEST_F(DesktopRocketTest, FlightPanelFollowsTheDesign) {
    auto* dock = workspace.findChild<QDockWidget*>("rocketDock");
    EXPECT_TRUE(dock->isHidden());
    Click("rocketFlightButton");
    EXPECT_FALSE(dock->isHidden());
    EXPECT_TRUE(Shown("rocketNotes").contains("no rocket")) << Shown("rocketNotes").toStdString();

    BuildRocket();
    EXPECT_EQ(Value("rocketLength"), 330.0);
    EXPECT_EQ(Shown("rocketHeight"), "-");
    const double lightMass = Value("rocketMass");
    ReadMotor(WriteMotors("one.eng", kTestMotor));
    EXPECT_NEAR(Value("rocketMass"), lightMass + 24.0, 0.11);
    EXPECT_GT(Value("rocketHeight"), 50.0);
    EXPECT_GT(Value("rocketDescent"), 1.0);
    EXPECT_TRUE(Shown("rocketDelay").contains("nearest")) << Shown("rocketDelay").toStdString();

    const double stability = Value("rocketStability");
    auto fins = session.ListFeatures()[2];
    fins.parameters["span"] = 60.0;
    ASSERT_TRUE(session.UpdateFeature(fins).ok);
    workspace.RefreshFromDocument();
    EXPECT_GT(Value("rocketStability"), stability);

    workspace.findChild<QPushButton*>("removeMotorButton")->click();
    EXPECT_EQ(Shown("rocketHeight"), "-");
}

TEST_F(DesktopRocketTest, ThinFinsAreReportedBeforeTheyBreak) {
    ClickAndAccept("noseConeButton");
    ClickAndAccept("bodyTubeButton");
    ClickAndAccept("rocketFinsButton", {{"thickness", 0.8}});
    ClickAndAccept("motorMountButton");
    const double thin = Value("rocketFlutter");
    EXPECT_GT(thin, 20.0);
    EXPECT_FALSE(Shown("rocketNotes").contains("flutter"));
    ReadMotor(WriteMotors("one.eng", kTestMotor));
    EXPECT_TRUE(Shown("rocketNotes").contains("would flutter and break")) << Shown("rocketNotes").toStdString();
}

TEST_F(DesktopRocketTest, WeakTubesAreReportedBeforeTheyBuckle) {
    ClickAndAccept("noseConeButton");
    ClickAndAccept("bodyTubeButton");
    ClickAndAccept("rocketFinsButton");
    ClickAndAccept("motorMountButton");
    const double normal = Value("rocketTubes");
    EXPECT_GT(normal, 50.0);
    ReadMotor(WriteMotors("one.eng", kTestMotor));
    EXPECT_TRUE(Shown("rocketTubes").contains("% used")) << Shown("rocketTubes").toStdString();
    EXPECT_FALSE(Shown("rocketNotes").contains("buckl")) << Shown("rocketNotes").toStdString();

    auto parts = session.ListFeatures();
    const auto tube = std::ranges::find(parts, spark3d::document::FeatureType::RocketTube, &spark3d::document::FeatureNode::type);
    ASSERT_NE(tube, parts.end());
    tube->parameters[spark3d::document::param::kThickness] = 0.03;
    ASSERT_TRUE(session.UpdateFeature(*tube).ok);
    workspace.RefreshFromDocument();
    EXPECT_LT(Value("rocketTubes"), normal);
    EXPECT_TRUE(Shown("rocketNotes").contains("would buckle")) << Shown("rocketNotes").toStdString();
}

#ifdef SPARK3D_HAS_SIMULATION
TEST_F(DesktopRocketTest, FinStrengthBecomesAStudy) {
    BuildRocket();
    auto* check = workspace.findChild<QPushButton*>("finStrengthButton");
    ASSERT_NE(check, nullptr);
    EXPECT_FALSE(check->isEnabled()); // There is no speed yet.
    ReadMotor(WriteMotors("one.eng", kTestMotor));
    ASSERT_TRUE(check->isEnabled());
    check->click();
    auto* studies = workspace.findChild<QComboBox*>("studyChoice");
    ASSERT_EQ(studies->count(), 1);
    EXPECT_TRUE(studies->currentText().startsWith("Strength of Fins")) << studies->currentText().toStdString();
    EXPECT_NE(status.find("Press Simulate"), std::string::npos) << status;
    EXPECT_EQ(workspace.findChild<QTabWidget*>("InventorRibbon")->tabText(
                  workspace.findChild<QTabWidget*>("InventorRibbon")->currentIndex()), "Simulate");
}

TEST_F(DesktopRocketTest, DetailedAirflowBecomesAStudyOfTheWholeRocket) {
    auto* airflow = workspace.findChild<QPushButton*>("rocketAirflowButton");
    ASSERT_NE(airflow, nullptr);
    EXPECT_FALSE(airflow->isEnabled());
    BuildRocket();
    ASSERT_TRUE(airflow->isEnabled()); // Also without a motor
    airflow->click();
    auto* study = Row("Air around Nose Cone1");
    ASSERT_NE(study, nullptr);
    EXPECT_EQ(study->toolTip(0), "Flow study of the whole rocket") << study->toolTip(0).toStdString();
    ASSERT_EQ(study->childCount(), 2);
    EXPECT_EQ(study->child(0)->text(0), "Air at the launch site");
    const QString wind = study->child(1)->text(0);
    EXPECT_TRUE(wind.startsWith("Air at 80 m/s (quick estimate: ")) << wind.toStdString();
    EXPECT_NE(status.find("Press Simulate"), std::string::npos) << status;
    EXPECT_EQ(study->foreground(0).style(), Qt::NoBrush); // No warning about a missing body
}

TEST_F(DesktopRocketTest, DetailedAirflowShowsTheDrag) {
    if (!spark3d::simulation::FlowSolverIsInstalled()) {
        GTEST_SKIP() << "OpenFOAM is not installed";
    }
    ClickAndAccept("noseConeButton", {{"length", 40.0}});
    ClickAndAccept("bodyTubeButton", {{"length", 80.0}});
    workspace.findChild<QPushButton*>("rocketAirflowButton")->click();
    ClickAndAccept("meshSettingsButton", {{"automaticSize", 0}, {"elementSize", 9.0}}); // Coarse, to be fast
    Click("solveButton");
    ASSERT_NE(status.find("with a drag of "), std::string::npos) << status;
    auto* study = Row("Air around Nose Cone1");
    ASSERT_NE(study, nullptr);
    const QString results = study->child(study->childCount() - 1)->text(0);
    const auto number = [](const QString& text, const char* pattern) {
        return QRegularExpression(QLatin1String(pattern)).match(text).captured(1).toDouble();
    };
    const double drag = number(results, "^Results: ([0-9.]+) N of drag$");
    const double estimate = number(study->child(1)->text(0), "estimate: ([0-9.]+) N");
    ASSERT_GT(estimate, 0.0);
    EXPECT_GT(drag, 0.5 * estimate) << results.toStdString();
    EXPECT_LT(drag, 2.0 * estimate) << results.toStdString();
    EXPECT_EQ(workspace.findChild<QComboBox*>("flowViewChoice")->currentText(), "Cut across Y");
}

// A plate held at one edge under an even load bends by p L^4 / (8 E t^3 / 12) at its free edge. A wide plate bends
// up to 9 % less, because its material can't narrow (Poisson's ratio 0.3).
TEST_F(DesktopRocketTest, FinStrengthMatchesAHandCalculation) {
    if (!spark3d::simulation::SolverIsInstalled()) {
        GTEST_SKIP() << "CalculiX is not installed";
    }
    const double chord = 50.0;
    const double span = 40.0;
    const double thickness = 2.0;
    ClickAndAccept("noseConeButton");
    ClickAndAccept("bodyTubeButton");
    ClickAndAccept("rocketFinsButton", {{"rootChord", chord}, {"tipChord", chord}, {"sweep", 0.0}, {"span", span},
                                        {"thickness", thickness}});
    ClickAndAccept("motorMountButton");
    ReadMotor(WriteMotors("one.eng", kTestMotor));
    workspace.findChild<QPushButton*>("finStrengthButton")->click();
    // The corner stress grows with Poisson's ratio, which the beam formula leaves out. So it is fixed here,
    // whatever the library has for the material.
    const int own = static_cast<int>(spark3d::materials::Library().size());
    ClickAndAccept("studyMaterialButton", {{"studyMaterial", own}, {"poissonRatio", 0.3}});
    Click("solveButton");
    ASSERT_TRUE(status.starts_with("It holds")) << status;
    const QString path = folder.filePath("strength.html");
    PickFile(path);
    Click("reportButton");
    QFile file(path);
    ASSERT_TRUE(file.open(QIODevice::ReadOnly)) << status;
    QString page = QString::fromUtf8(file.readAll());
    page.replace(QRegularExpression("<[^>]*>"), " ");
    const auto number = [&page](const char* pattern) {
        return QRegularExpression(QLatin1String(pattern)).match(page).captured(1).toDouble();
    };
    const double force = number("Force\\s+([0-9.]+) N on 1 face");
    const double stiffness = number("Young's modulus\\)\\s+([0-9.]+) MPa");
    const double bending = number("\\sDisplacement\\s+[0-9.]+ mm\\s+([0-9.]+) mm");
    const double tension = number("Highest tension\\s+[-0-9.]+ MPa\\s+([0-9.]+) MPa");
    ASSERT_GT(force, 0.0);
    ASSERT_GT(stiffness, 0.0);
    const double pressure = force / (chord * span);
    const double beam = pressure * std::pow(span, 4) * 12.0 / (8.0 * stiffness * std::pow(thickness, 3));
    EXPECT_GT(bending, 0.89 * beam);
    EXPECT_LT(bending, 1.01 * beam);
    // The corners of the root carry a little more than the beam's 3 p L^2 / t^2.
    EXPECT_NEAR(tension / (3.0 * pressure * std::pow(span / thickness, 2)), 1.1, 0.15);
}
#endif

TEST_F(DesktopRocketTest, FlightPanelExplainsWhatIsWrong) {
    ClickAndAccept("noseConeButton", {{"thickness", 0}});
    Click("rocketFlightButton");
    ReadMotor(WriteMotors("thick.eng", "F1 24 70 5 0.02 0.04 Test\n 0.1 20\n 1.0 0\n"));
    EXPECT_TRUE(Shown("rocketNotes").contains("Add a body tube")) << Shown("rocketNotes").toStdString();
    ClickAndAccept("bodyTubeButton");
    EXPECT_TRUE(Shown("rocketNotes").contains("unstable")) << Shown("rocketNotes").toStdString();
    EXPECT_NE(Shown("rocketHeight"), "-"); // It fits the body tube itself.
    ClickAndAccept("motorMountButton");
    EXPECT_TRUE(Shown("rocketNotes").contains("too thick")) << Shown("rocketNotes").toStdString();
    EXPECT_EQ(Shown("rocketHeight"), "-");
}

TEST_F(DesktopRocketTest, FileWithSeveralMotorsAsksWhichOne) {
    const QByteArray two = QByteArray(kTestMotor) + "T20 18 70 5 0.012 0.024 Test\n 0.1 28\n 1.0 0\n";
    const QString path = WriteMotors("two.eng", two);
    PickFile(path);
    QTimer answer;
    QObject::connect(&answer, &QTimer::timeout, [&]() {
        if (auto* ask = qobject_cast<QInputDialog*>(QApplication::activeModalWidget())) {
            answer.stop();
            ask->setTextValue(ask->comboBoxItems().at(1));
            ask->accept();
        }
    });
    answer.start(10);
    workspace.findChild<QPushButton*>("readMotorButton")->click();
    EXPECT_TRUE(Shown("rocketMotor").contains("T20")) << Shown("rocketMotor").toStdString();
}

TEST_F(DesktopRocketTest, FileWithoutMotorsIsRefused) {
    Answer(QMessageBox::Ok);
    PickFile(WriteMotors("none.eng", "just words\n"));
    // The file dialog opens before the message, so the answer waits for its turn.
    workspace.findChild<QPushButton*>("readMotorButton")->click();
    EXPECT_TRUE(Shown("rocketMotor").contains("No motor"));
}

TEST_F(DesktopRocketTest, EveryStageGetsItsMotor) {
    BuildRocket();
    auto* stage = workspace.findChild<QComboBox*>("rocketStage");
    EXPECT_TRUE(stage->isHidden());
    ReadMotor(WriteMotors("one.eng", kTestMotor));
    const double alone = Value("rocketHeight");
    ClickAndAccept("bodyTubeButton", {{"length", 100}, {"newStage", 1}});
    ClickAndAccept("rocketFinsButton", {{"span", 60}});
    ClickAndAccept("motorMountButton");
    ASSERT_FALSE(stage->isHidden());
    ASSERT_EQ(stage->count(), 2);
    EXPECT_TRUE(Shown("rocketNotes").contains("Bottom stage: ")) << Shown("rocketNotes").toStdString();
    EXPECT_EQ(Shown("rocketHeight"), "-");

    auto* drop = workspace.findChild<QDoubleSpinBox*>("dropDelay");
    EXPECT_TRUE(drop->parentWidget()->isHidden()); // The top stage does not drop off.
    stage->setCurrentIndex(1);
    emit stage->activated(1);
    EXPECT_FALSE(drop->parentWidget()->isHidden());
    EXPECT_TRUE(Shown("rocketMotor").contains("No motor"));
    ReadMotor(WriteMotors("two.eng", kTestMotor));
    EXPECT_EQ(stage->currentIndex(), 1);
    EXPECT_GT(Value("rocketHeight"), alone);
    EXPECT_TRUE(Shown("rocketStages").contains("Bottom stage drops off after 1.9 s")) << Shown("rocketStages").toStdString();
    drop->setValue(0.5);
    EXPECT_TRUE(Shown("rocketStages").contains("after 2.4 s")) << Shown("rocketStages").toStdString();
    workspace.findChild<QDoubleSpinBox*>("lightDelay")->setValue(60.0);
    EXPECT_TRUE(Shown("rocketNotes").contains("before its last stage lights")) << Shown("rocketNotes").toStdString();
    workspace.findChild<QDoubleSpinBox*>("lightDelay")->setValue(0.0);
#ifdef SPARK3D_HAS_ROCKET_FLIGHT
    workspace.findChild<QPushButton*>("flyRocketButton")->click();
    EXPECT_TRUE(Shown("rocketFlown").contains("Bottom stage drops off after 2.4 s")) << Shown("rocketFlown").toStdString();
#endif
}

TEST_F(DesktopRocketTest, SideBoostersGetTheirMotorAndDropOff) {
    BuildRocket();
    ReadMotor(WriteMotors("one.eng", kTestMotor));
    const double alone = Value("rocketHeight");
    ClickAndAccept("sideBoostersButton", {{"count", 2}, {"offset", 60}});
    ClickAndAccept("bodyTubeButton", {{"length", 100}});
    ClickAndAccept("rocketFinsButton");
    ClickAndAccept("motorMountButton");
    EXPECT_TRUE(refusal.empty()) << refusal;
    const auto rockets = spark3d::document::RocketsOf(session.ListFeatures());
    ASSERT_EQ(rockets.size(), 1U);
    ASSERT_EQ(rockets[0].design.sides.size(), 1U);
    EXPECT_EQ(rockets[0].design.sides[0].design.body.size(), 2U);
    // An 18 mm motor does not fit in the thin tube, so the panel starts with the next smaller size.
    EXPECT_NEAR(rockets[0].design.sides[0].design.MountOf(0).diameter, 0.0132, 1e-9);
    ClickAndAccept("motorMountButton");
    EXPECT_FALSE(refusal.empty()); // It has one already.
    EXPECT_TRUE(Shown("rocketNotes").contains("have no motor, so they stay")) << Shown("rocketNotes").toStdString();
    EXPECT_LT(Value("rocketHeight"), alone);

    auto* stage = workspace.findChild<QComboBox*>("rocketStage");
    ASSERT_EQ(stage->count(), 2);
    EXPECT_EQ(stage->itemText(0), "Rocket");
    stage->setCurrentIndex(1);
    emit stage->activated(1);
    EXPECT_TRUE(Shown("rocketMotor").contains("No motor"));
    ReadMotor(WriteMotors("side.eng", QByteArray(kTestMotor).replace("T10 18 70", "T9 13 45")));
    EXPECT_GT(Value("rocketHeight"), alone);
    EXPECT_TRUE(Shown("rocketStages").contains("(2) drop off after 1.9 s")) << Shown("rocketStages").toStdString();
#ifdef SPARK3D_HAS_ROCKET_FLIGHT
    workspace.findChild<QPushButton*>("flyRocketButton")->click();
    EXPECT_TRUE(Shown("rocketFlown").contains("(2) drop off after 1.9 s")) << Shown("rocketFlown").toStdString();
#endif
}

#ifdef SPARK3D_HAS_ROCKET_FLIGHT
TEST_F(DesktopRocketTest, WindCarriesTheRocketAway) {
    BuildRocket();
    auto* fly = workspace.findChild<QPushButton*>("flyRocketButton");
    EXPECT_FALSE(fly->isEnabled()); // No motor yet
    ReadMotor(WriteMotors("one.eng", kTestMotor));
    ASSERT_TRUE(fly->isEnabled());
    workspace.findChild<QDoubleSpinBox*>("windSpeed")->setValue(5.0);
    workspace.findChild<QDoubleSpinBox*>("windFrom")->setValue(270.0);
    fly->click();
    EXPECT_TRUE(Shown("rocketFlown").contains("Highest point")) << Shown("rocketFlown").toStdString();
    EXPECT_TRUE(Shown("rocketFlown").contains("to the east")) << Shown("rocketFlown").toStdString();
    // Any change makes the result old.
    workspace.findChild<QDoubleSpinBox*>("ejectionDelay")->setValue(0.1);
    EXPECT_TRUE(Shown("rocketFlown").isEmpty());
    fly->click();
    EXPECT_TRUE(Shown("rocketFlown").contains("may tear off")) << Shown("rocketFlown").toStdString();
    auto* delay = workspace.findChild<QDoubleSpinBox*>("ejectionDelay");
    delay->setValue(0.0);
    EXPECT_EQ(delay->text(), "At the top");
    fly->click();
    EXPECT_FALSE(Shown("rocketFlown").contains("may tear off")) << Shown("rocketFlown").toStdString();
}
#endif

TEST_F(DesktopRocketTest, SmallParachuteAtTheTopAndLargeOneLower) {
    BuildRocket();
    ReadMotor(WriteMotors("one.eng", kTestMotor));
    auto* delay = workspace.findChild<QDoubleSpinBox*>("ejectionDelay");
    EXPECT_TRUE(delay->isEnabled());
    EXPECT_TRUE(workspace.findChild<QLabel*>("rocketDrogue")->isHidden());
    const double alone = Value("rocketDescent");

    auto load = session.ListFeatures().back();
    load.parameters["opensAt"] = 2.0;
    load.parameters["openHeight"] = 30.0;
    ASSERT_TRUE(session.UpdateFeature(load).ok);
    workspace.RefreshFromDocument();
    EXPECT_FALSE(delay->isEnabled()); // Nothing waits for the charge of the motor.
    EXPECT_FALSE(workspace.findChild<QLabel*>("rocketDrogue")->isHidden());
    EXPECT_EQ(Shown("rocketDrogue"), "Falls freely");
    EXPECT_TRUE(Shown("rocketNotes").contains("opens at 30 m")) << Shown("rocketNotes").toStdString();

    ClickAndUse("rocketLoadButton", [&](QDialog& panel) {
        auto* opens = panel.findChild<QComboBox*>("opensAt");
        auto* height = panel.findChild<QDoubleSpinBox*>("openHeight");
        ASSERT_TRUE(opens && height);
        EXPECT_FALSE(height->isVisibleTo(&panel));
        opens->setCurrentIndex(2);
        EXPECT_TRUE(height->isVisibleTo(&panel));
        EXPECT_TRUE(height->text().endsWith(" m")) << height->text().toStdString();
        panel.findChild<QComboBox*>("type")->setCurrentIndex(2); // Ballast
        EXPECT_FALSE(opens->isVisibleTo(&panel));
        EXPECT_FALSE(height->isVisibleTo(&panel));
        Accept(panel, {{"type", 0}, {"opensAt", 1}, {"canopy", 100.0}, {"mass", 0.1}});
    });
    EXPECT_DOUBLE_EQ(session.ListFeatures().back().parameters.at("opensAt"), 1.0);
    EXPECT_GT(Value("rocketDrogue"), 2.0 * Value("rocketDescent"));
    EXPECT_LT(Value("rocketDescent"), alone);
    EXPECT_FALSE(Shown("rocketNotes").contains("falls fast"));
#ifdef SPARK3D_HAS_ROCKET_FLIGHT
    workspace.findChild<QPushButton*>("flyRocketButton")->click();
    EXPECT_TRUE(Shown("rocketFlown").contains("at 30 m, at a speed of")) << Shown("rocketFlown").toStdString();
#endif
}

TEST_F(DesktopRocketTest, InchDocumentShowsFeetAndMilesPerHour) {
    BuildRocket();
    ReadMotor(WriteMotors("one.eng", kTestMotor));
    const double meters = Value("rocketHeight");
    ASSERT_TRUE(spark3d::document::SetUnit(session, spark3d::document::LengthUnit::Inch).ok);
    workspace.RefreshFromDocument();
    EXPECT_TRUE(Shown("rocketHeight").endsWith(" ft")) << Shown("rocketHeight").toStdString();
    EXPECT_NEAR(Value("rocketHeight"), meters / 0.3048, 2.5);
    EXPECT_TRUE(Shown("rocketSpeed").contains(" mph (Mach ")) << Shown("rocketSpeed").toStdString();
    EXPECT_TRUE(Shown("rocketRailExit").endsWith(" ft/s)")) << Shown("rocketRailExit").toStdString();
    auto* rail = workspace.findChild<QDoubleSpinBox*>("railLength");
    EXPECT_EQ(rail->suffix(), " ft");
    EXPECT_NEAR(rail->value(), 3.28, 1e-9);
    rail->setValue(6.0);
    EXPECT_NEAR(rail->value(), 6.0, 1e-9);
    EXPECT_NE(workspace.findChild<spark3d::ui::desktop::RocketPanel*>()->SetupText().find("1.8288"), std::string::npos);
    auto* wind = workspace.findChild<QDoubleSpinBox*>("windSpeed");
    EXPECT_EQ(wind->suffix(), " mph");
    wind->setValue(10.0);
    EXPECT_NE(workspace.findChild<spark3d::ui::desktop::RocketPanel*>()->SetupText().find("wind 4.470"), std::string::npos);
#ifdef SPARK3D_HAS_ROCKET_FLIGHT
    workspace.findChild<QPushButton*>("flyRocketButton")->click();
    EXPECT_TRUE(Shown("rocketFlown").contains(" ft after ")) << Shown("rocketFlown").toStdString();
#endif
    ClickAndUse("rocketLoadButton", [&](QDialog& panel) {
        auto* height = panel.findChild<QDoubleSpinBox*>("openHeight");
        EXPECT_EQ(height->suffix(), " ft");
        EXPECT_DOUBLE_EQ(height->value(), 500.0);
        Accept(panel, {{"opensAt", 2}, {"openHeight", 700.0}});
    });
    EXPECT_NEAR(session.ListFeatures().back().parameters.at("openHeight"), 213.36, 1e-9);

    ASSERT_TRUE(spark3d::document::SetUnit(session, spark3d::document::LengthUnit::Millimeter).ok);
    workspace.RefreshFromDocument();
    EXPECT_NEAR(rail->value(), 1.83, 1e-9);
    EXPECT_EQ(wind->suffix(), " m/s");
}

#ifdef SPARK3D_HAS_ROCKET_FLIGHT
TEST_F(DesktopRocketTest, LandingMapShowsManyLaunches) {
    BuildRocket();
    auto* open = workspace.findChild<QPushButton*>("landingMapButton");
    EXPECT_FALSE(open->isEnabled()); // No motor yet
    ReadMotor(WriteMotors("one.eng", kTestMotor));
    workspace.findChild<QDoubleSpinBox*>("windSpeed")->setValue(4.0);
    ASSERT_TRUE(open->isEnabled());
    bool wasShown = false;
    QTimer::singleShot(0, [&]() {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        ASSERT_NE(dialog, nullptr);
        EXPECT_EQ(dialog->findChild<QDoubleSpinBox*>("spreadDelay"), nullptr); // It opens at the top.
        dialog->findChild<QDoubleSpinBox*>("spreadWind")->setValue(2.0);
        dialog->findChild<QSpinBox*>("spreadLaunches")->setValue(10);
        dialog->findChild<QPushButton*>("spreadCalculate")->click();
        const auto* map = dialog->findChild<spark3d::ui::desktop::LandingMap*>("landingMap");
        EXPECT_EQ(map->Spread().points.size(), 10U);
        const QString result = dialog->findChild<QLabel*>("spreadResult")->text();
        EXPECT_TRUE(result.contains("9 of 10 launches land within")) << result.toStdString();
        EXPECT_FALSE(dialog->grab().isNull());
        wasShown = true;
        dialog->reject();
    });
    open->click();
    EXPECT_TRUE(wasShown);
}
#endif

#if defined(SPARK3D_HAS_ROCKET_FLIGHT) && defined(SPARK3D_HAS_AIRCRAFT)
TEST_F(DesktopRocketTest, FlightPlaysInTheViewWithTheNoseAhead) {
    auto* view = new spark3d::viewport::ViewportWidget;
    QObject::connect(&workspace, &DesktopWorkspace::DocumentMutated, &workspace, [&]() { view->SyncDocument(session); });
    workspace.AttachViewport(view);
    view->hide(); // Drawing it needs OpenGL, which these tests do without.
    BuildRocket();
    ReadMotor(WriteMotors("one.eng", kTestMotor));
    auto* show = workspace.findChild<QPushButton*>("playRocketButton");
    EXPECT_TRUE(show->isHidden());
    const auto before = view->CaptureCameraState();
    workspace.findChild<QPushButton*>("flyRocketButton")->click();
    ASSERT_FALSE(show->isHidden());
    show->click();
    auto* player = workspace.findChild<spark3d::ui::desktop::FlightPlayer*>();
    ASSERT_NE(player, nullptr);
    EXPECT_TRUE(player->IsShown());
    EXPECT_TRUE(view->HasResult());
    player->findChild<QToolButton*>("playFlight")->click(); // Pause
    EXPECT_EQ(player->findChild<QComboBox*>("flightGraphChoice")->count(), 3); // No motors, no battery
    auto* time = player->findChild<QSlider*>("flightTime");
    time->setValue(100); // Two seconds, on the way up
    EXPECT_GT(view->CaptureCameraState().focalPoint[2] - before.focalPoint[2], 50'000.0);
    EXPECT_TRUE(player->findChild<QLabel*>("flightValues")->text().contains("Pitch: 90"))
        << player->findChild<QLabel*>("flightValues")->text().toStdString();

    // Another wind makes the flight old, and the model goes back.
    workspace.findChild<QDoubleSpinBox*>("windSpeed")->setValue(3.0);
    EXPECT_FALSE(player->IsShown());
    EXPECT_FALSE(view->HasResult());
    EXPECT_TRUE(show->isHidden());
    EXPECT_EQ(view->CaptureCameraState(), before);

    workspace.findChild<QPushButton*>("flyRocketButton")->click();
    show->click();
    EXPECT_TRUE(player->IsShown());
    workspace.findChild<QTabWidget*>("InventorRibbon")->setCurrentIndex(0); // Another tab ends it
    EXPECT_FALSE(player->IsShown());
    EXPECT_FALSE(view->HasResult());
    workspace.ReleaseViewport();
}
#endif

TEST_F(DesktopRocketTest, MotorAndSiteAreSavedWithTheDocument) {
    BuildRocket();
    ReadMotor(WriteMotors("one.eng", kTestMotor));
    workspace.findChild<QDoubleSpinBox*>("railLength")->setValue(1.8);
    workspace.findChild<QDoubleSpinBox*>("siteHeight")->setValue(1200.0);
    const QString height = Shown("rocketHeight");
    const QString path = folder.filePath("rocket.SPARK");
    PickFile(path);
    Run("file.save_as");
    ASSERT_TRUE(QFile::exists(path)) << status;
    EXPECT_FALSE(workspace.IsModified());

    workspace.findChild<QDoubleSpinBox*>("railLength")->setValue(1.0);
    EXPECT_TRUE(workspace.IsModified());
    workspace.findChild<QDoubleSpinBox*>("railLength")->setValue(1.8);
    EXPECT_FALSE(workspace.IsModified());

    Run("file.new");
    EXPECT_TRUE(Shown("rocketMotor").contains("No motor"));
    EXPECT_DOUBLE_EQ(workspace.findChild<QDoubleSpinBox*>("railLength")->value(), 1.0);
    ASSERT_TRUE(workspace.OpenFile(path)) << status;
    EXPECT_FALSE(workspace.IsModified());
    EXPECT_DOUBLE_EQ(workspace.findChild<QDoubleSpinBox*>("siteHeight")->value(), 1200.0);
    EXPECT_EQ(Shown("rocketHeight"), height);
}

/// Picks the first row that a search finds in the list that opens next.
class DesktopRocketListTest : public DesktopRocketTest {
protected:
    void PickRow(const QString& search, int expectedRows = 0) {
        QTimer::singleShot(0, [search, expectedRows]() {
            auto* list = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            ASSERT_NE(list, nullptr);
            auto* rows = list->findChild<QTreeWidget*>("readyRows");
            ASSERT_NE(rows, nullptr);
            list->findChild<QLineEdit*>("readySearch")->setText(search);
            QTreeWidgetItem* first = nullptr;
            int shown = 0;
            for (int i = 0; i < rows->topLevelItemCount(); ++i) {
                if (!rows->topLevelItem(i)->isHidden()) {
                    first = first ? first : rows->topLevelItem(i);
                    ++shown;
                }
            }
            if (expectedRows > 0) {
                EXPECT_EQ(shown, expectedRows);
            }
            if (!first) {
                list->reject();
                FAIL() << "nothing found for " << search.toStdString();
            }
            rows->setCurrentItem(first);
            list->accept();
        });
    }
};

TEST_F(DesktopRocketListTest, EveryReadyMotorAndPartCanBeUsed) {
    using namespace spark3d;
    const auto read = [](const char* path) {
        QFile file{QString::fromLatin1(path)};
        EXPECT_TRUE(file.open(QIODevice::ReadOnly)) << path;
        return file.readAll().toStdString();
    };
    const auto motors = rocketry::ReadRaspMotors(read(SPARK3D_ROCKET_DATA "/motors.eng"));
    EXPECT_EQ(motors.motors.size(), 424U);
    EXPECT_TRUE(motors.problems.empty()) << motors.problems.front();
    for (const auto& m : motors.motors) {
        EXPECT_GT(m.TotalImpulse(), 0.1) << m.name;
        EXPECT_LT(m.propellantMass, m.totalMass) << m.name;
        // Solid and hybrid propellants give 300 to 2700 newton seconds per kilogram.
        EXPECT_GT(m.TotalImpulse() / m.propellantMass, 300.0) << m.manufacturer << m.name;
        EXPECT_LT(m.TotalImpulse() / m.propellantMass, 2700.0) << m.manufacturer << m.name;
    }
    const auto parts = rocketry::ReadPartsCatalog(read(SPARK3D_ROCKET_DATA "/rocket_parts.csv"));
    EXPECT_EQ(parts.parts.size(), 2512U);
    EXPECT_TRUE(parts.problems.empty()) << parts.problems.front();
}

TEST_F(DesktopRocketListTest, ReadyPartsFillThePanels) {
    ClickAndUse("noseConeButton", [&](QDialog& panel) {
        PickRow("Estes PRP-1H");
        panel.findChild<QPushButton*>("readyPart")->click();
        Accept(panel);
    });
    ExpectAdded(FeatureType::RocketNose, 1);
    auto nose = session.ListFeatures()[0].parameters;
    EXPECT_NEAR(nose.at("diameter"), 24.74, 1e-6);
    EXPECT_NEAR(nose.at("mass"), 6.464, 1e-6);
    ClickAndUse("bodyTubeButton", [&](QDialog& panel) {
        PickRow("SEMROC BT-50");
        panel.findChild<QPushButton*>("readyPart")->click();
        Accept(panel);
    });
    ExpectAdded(FeatureType::RocketTube, 2);
    EXPECT_GT(session.ListFeatures()[1].parameters.at("density"), 100.0);
    ClickAndUse("rocketTransitionButton", [&](QDialog& panel) {
        PickRow("TA5560A");
        panel.findChild<QPushButton*>("readyPart")->click();
        Accept(panel);
    });
    ClickAndUse("launchLugButton", [&](QDialog& panel) {
        PickRow("SEMROC LL-2");
        panel.findChild<QPushButton*>("readyPart")->click();
        Accept(panel, {{"offset", 0}});
    });
    ExpectAdded(FeatureType::RocketLug, 4);
    ClickAndUse("rocketLoadButton", [&](QDialog& panel) {
        PickRow("PK-24A");
        panel.findChild<QPushButton*>("readyPart")->click();
        Accept(panel);
    });
    ExpectAdded(FeatureType::RocketLoad, 5);
    EXPECT_NEAR(session.ListFeatures().back().parameters.at("canopy"), 609.6, 1e-6);
}

TEST_F(DesktopRocketTest, AMotorIsLookedUpOnline) {
    BuildRocket();
    auto* button = workspace.findChild<QPushButton*>("lookUpMotorButton");
    if (!button) {
        GTEST_SKIP() << "Built without the lookup";
    }
    spark3d::test::MotorSite site;
    workspace.findChild<spark3d::ui::desktop::RocketPanel*>()->setProperty("motorLookupAddress", site.Address());
    int step = 0;
    int waits = 0;
    QString note;
    QTimer timer;
    QObject::connect(&timer, &QTimer::timeout, [&] {
        auto* dialog = workspace.findChild<QDialog*>("motorLookup");
        if (!dialog) {
            return;
        }
        auto* rows = dialog->findChild<QTreeWidget*>("lookupRows");
        auto* ok = dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok);
        note = dialog->findChild<QLabel*>("lookupNote")->text();
        if (step == 0) {
            EXPECT_FALSE(ok->isEnabled());
            dialog->findChild<QLineEdit*>("lookupText")->setText("c6");
            dialog->findChild<QPushButton*>("lookupSearch")->click();
            ++step;
        } else if (step == 1 && rows->topLevelItemCount() > 0) {
            EXPECT_EQ(rows->topLevelItemCount(), 2);
            EXPECT_TRUE(note.contains("Too thick for this rocket: 1")) << note.toStdString();
            rows->topLevelItem(0)->setSelected(true);
            EXPECT_TRUE(ok->isEnabled());
            ok->click();
            ++step;
        } else if (++waits > 500) { // Never wait forever
            dialog->reject();
        }
    });
    timer.start(20);
    button->click();
    EXPECT_TRUE(Shown("rocketMotor").contains("C6")) << Shown("rocketMotor").toStdString() << note.toStdString();
    EXPECT_GT(Value("rocketHeight"), 50.0);
    EXPECT_EQ(site.requests.size(), 2U);
    EXPECT_TRUE(workspace.IsModified());
}

TEST_F(DesktopRocketListTest, OnlyMotorsThatFitAreListed) {
    BuildRocket();
    PickRow("Estes C6");
    workspace.findChild<QPushButton*>("chooseMotorButton")->click();
    EXPECT_TRUE(Shown("rocketMotor").contains("C6")) << Shown("rocketMotor").toStdString();
    EXPECT_TRUE(Shown("rocketMotor").contains("Class C")) << Shown("rocketMotor").toStdString();
    EXPECT_GT(Value("rocketHeight"), 50.0);
    EXPECT_TRUE(workspace.IsModified());
}

} // namespace
