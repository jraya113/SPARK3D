#include "desktop_test_fixture.hpp"
#include "spark3d/document/rocket_parts.hpp"

#include <QDockWidget>
#include <QInputDialog>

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

TEST_F(DesktopRocketTest, MotorAndSiteAreSavedWithTheDocument) {
    BuildRocket();
    ReadMotor(WriteMotors("one.eng", kTestMotor));
    workspace.findChild<QDoubleSpinBox*>("railLength")->setValue(1.8);
    workspace.findChild<QDoubleSpinBox*>("siteHeight")->setValue(1200.0);
    const QString height = Shown("rocketHeight");
    const QString path = folder.filePath("rocket.spark3d");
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

} // namespace
