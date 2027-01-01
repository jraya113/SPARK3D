#include "desktop_test_fixture.hpp"

#include "spark3d/materials/material_library.hpp"
#include "spark3d/simulation/run_study.hpp"
#include "spark3d/viewport/compare_view.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <algorithm>

#include <QCheckBox>
#include <QLabel>
#include <QLineEdit>
#include <QSlider>
#include <QPushButton>
#include <QTableWidget>
#include <QTimer>
#include <QTabWidget>

namespace {

class DesktopSimulationTest : public DesktopWorkspaceTest {
protected:
    DesktopSimulationTest() {
        workspace.resize(1400, 900);
        body = AddBox(100, 10, 10);
        OpenTab(QStringLiteral("Simulate"));
    }

    void OpenTab(const QString& name) {
        auto* ribbon = workspace.findChild<QTabWidget*>(QStringLiteral("InventorRibbon"));
        for (int i = 0; i < ribbon->count(); ++i) {
            if (ribbon->tabText(i) == name) {
                ribbon->setCurrentIndex(i);
                return;
            }
        }
        FAIL() << name.toStdString();
    }

    QToolButton& Button(const char* name) { return *workspace.findChild<QToolButton*>(QString::fromLatin1(name)); }
    QComboBox& Choice(const char* name) { return *workspace.findChild<QComboBox*>(QString::fromLatin1(name)); }

    /// Clicks a button with these faces selected, as a user who picks them first.
    void AddOn(const QString& button, const std::string& face, const std::map<QString, double>& values = {}) {
        Select(face);
        ClickAndAccept(button, values);
        EXPECT_TRUE(Error().empty()) << button.toStdString() << ": " << Error();
    }

    /// A bar that is held at one end and pushed down with 100 N at the other.
    void MakeBar() {
        ClickAndAccept(QStringLiteral("newStudyButton"));
        AddOn(QStringLiteral("fixedSupportButton"), Face(body, {-1, 0, 0}));
        AddOn(QStringLiteral("forceLoadButton"), Face(body, {1, 0, 0}), {{"magnitude", 100.0}, {"direction", 6}});
    }

    std::string body;
};

TEST_F(DesktopSimulationTest, StudyShowsItsPartsInTheBrowser) {
    MakeBar();
    auto* study = Row("Study 1");
    ASSERT_NE(study, nullptr);
    ASSERT_EQ(study->childCount(), 3);
    EXPECT_EQ(study->child(1)->text(0), "Fixed 1");
    EXPECT_EQ(study->child(2)->text(0), "Force 1");
    EXPECT_TRUE(study->child(2)->toolTip(0).contains("100 N")) << study->child(2)->toolTip(0).toStdString();
    for (int i = 0; i < 3; ++i) {
        EXPECT_FALSE(study->child(i)->icon(0).isNull()) << i;
    }
}

TEST_F(DesktopSimulationTest, ALoadStartsAStudyWhenThereIsNone) {
    Select(Face(body, up));
    // The panel of the study comes first, then the one of the load.
    QTimer::singleShot(0, [&]() {
        auto* study = OpenDialog();
        ASSERT_NE(study, nullptr);
        ASSERT_NE(study->findChild<QComboBox*>(QStringLiteral("studyKind")), nullptr);
        QTimer::singleShot(0, [&]() {
            auto* load = OpenDialog();
            ASSERT_NE(load, nullptr);
            EXPECT_NE(load->findChild<QDoubleSpinBox*>(QStringLiteral("magnitude")), nullptr);
            load->reject();
        });
        study->accept();
    });
    Click(QStringLiteral("pressureLoadButton"));
    EXPECT_NE(Row("Study 1"), nullptr);
    EXPECT_EQ(Row("Pressure 1"), nullptr);
}

TEST_F(DesktopSimulationTest, EachKindOfStudyOffersItsLoads) {
    ClickAndAccept(QStringLiteral("newStudyButton"), {{"studyKind", 3}});
    EXPECT_TRUE(Button("temperatureLoadButton").isEnabled());
    EXPECT_FALSE(Button("forceLoadButton").isEnabled());
    EXPECT_FALSE(Button("fixedSupportButton").isEnabled());
    ClickAndAccept(QStringLiteral("newStudyButton"));
    EXPECT_FALSE(Button("temperatureLoadButton").isEnabled());
    EXPECT_TRUE(Button("forceLoadButton").isEnabled());
    EXPECT_EQ(Choice("studyChoice").count(), 2);
    EXPECT_EQ(Choice("studyChoice").currentText(), "Study 2");
}

TEST_F(DesktopSimulationTest, AFatigueStudyKeepsItsSettings) {
    ClickAndUse(QStringLiteral("newStudyButton"), [&](QDialog& panel) {
        const auto shown = [&panel](const char* name) { return !panel.findChild<QWidget*>(QString::fromLatin1(name))->isHidden(); };
        EXPECT_FALSE(shown("wantedCycles"));
        panel.findChild<QComboBox*>(QStringLiteral("studyKind"))->setCurrentIndex(9);
        EXPECT_TRUE(shown("wantedCycles"));
        EXPECT_FALSE(shown("loadHistory"));
        panel.findChild<QComboBox*>(QStringLiteral("loadCycle"))->setCurrentIndex(3);
        EXPECT_TRUE(shown("loadHistory"));
        panel.findChild<QLineEdit*>(QStringLiteral("loadHistory"))->setText(QStringLiteral("0 1 0.5"));
        Accept(panel, {{"wantedCycles", 50000.0}, {"surfaceFinish", 0}});
    });
    EXPECT_TRUE(Error().empty()) << Error();
    ClickAndUse(QStringLiteral("editStudyButton"), [&](QDialog& panel) {
        EXPECT_EQ(panel.findChild<QComboBox*>(QStringLiteral("studyKind"))->currentIndex(), 9);
        EXPECT_EQ(panel.findChild<QLineEdit*>(QStringLiteral("loadHistory"))->text(), "0 1 0.5");
        EXPECT_NEAR(panel.findChild<QDoubleSpinBox*>(QStringLiteral("wantedCycles"))->value(), 50000.0, 1.0e-6);
        EXPECT_EQ(panel.findChild<QComboBox*>(QStringLiteral("surfaceFinish"))->currentIndex(), 0);
        Accept(panel, {});
    });
    EXPECT_FALSE(Button("preloadButton").isEnabled());
    EXPECT_TRUE(Button("refineButton").isEnabled());
}

TEST_F(DesktopSimulationTest, TheStudyGuideSaysWhatComesNext) {
    auto* view = new spark3d::viewport::ViewportWidget(&workspace);
    workspace.AttachViewport(view);
    OpenTab(QStringLiteral("3D Model")); // The guide opens with the tab.
    OpenTab(QStringLiteral("Simulate"));
    auto& guide = Button("studyGuideButton");
    guide.setChecked(true);
    const auto next = [&]() {
        for (auto* step : workspace.findChild<QWidget*>(QStringLiteral("studyGuideDock"))->findChildren<QToolButton*>()) {
            if (step->accessibleName().startsWith("Next: ")) {
                return step->accessibleName();
            }
        }
        return QString();
    };
    EXPECT_TRUE(next().contains("Start a study")) << next().toStdString();
    MakeBar();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    EXPECT_TRUE(next().contains("Press Simulate")) << next().toStdString();
    if (spark3d::simulation::SolverIsInstalled()) {
        Click(QStringLiteral("solveButton"));
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        EXPECT_TRUE(workspace.findChild<QLabel*>(QStringLiteral("studyAnswer"))->text().startsWith("It holds"));
        EXPECT_TRUE(next().isEmpty()) << next().toStdString();
    }
    workspace.AttachViewport(nullptr);
    delete view;
}

TEST_F(DesktopSimulationTest, HeatSpotStartsInTheMiddleOfItsFaceAndShowsItsTemperature) {
    ClickAndAccept(QStringLiteral("newStudyButton"), {{"studyKind", 3}});
    ClickAndAccept(QStringLiteral("studyMaterialButton"), {{"conductivity", 50.0}});
    Select(Face(body, up));
    ClickAndUse(QStringLiteral("heatSpotLoadButton"), [&](QDialog& panel) {
        const auto value = [&panel](const char* name) { return panel.findChild<QDoubleSpinBox*>(QString::fromLatin1(name))->value(); };
        EXPECT_NEAR(value("spotX"), 50.0, 1.0e-6);
        EXPECT_NEAR(value("spotY"), 5.0, 1.0e-6);
        EXPECT_NEAR(value("spotZ"), 10.0, 1.0e-6);
        Accept(panel, {{"magnitude", 2.0}, {"spotDiameter", 4.0}, {"spotX", 20.0}});
    });
    ASSERT_NE(Row("Heat Spot 1"), nullptr) << Error();
    EXPECT_TRUE(Row("Heat Spot 1")->toolTip(0).contains("2 W in a spot of 4 mm at (20, 5, 10)")) << Row("Heat Spot 1")->toolTip(0).toStdString();
    AddOn(QStringLiteral("temperatureLoadButton"), Face(body, {-1, 0, 0}), {{"magnitude", 20.0}});
    if (!spark3d::simulation::SolverIsInstalled()) {
        GTEST_SKIP() << "CalculiX is not installed";
    }
    Click(QStringLiteral("solveButton"));
    EXPECT_TRUE(Error().empty()) << Error();
    const auto* study = Row("Study 1");
    ASSERT_NE(study, nullptr);
    const QString text = study->child(1)->text(0);
    ASSERT_TRUE(text.startsWith("Heat Spot 1: ") && text.endsWith(QStringLiteral(" °C"))) << text.toStdString();
    // 8 K along the bar, and more in the spot itself
    const double celsius = QLocale().toDouble(text.mid(13, text.size() - 16));
    EXPECT_GT(celsius, 28.0);
    EXPECT_LT(celsius, 45.0);
}

TEST_F(DesktopSimulationTest, APrintedPartHasItsOwnPanelRowAndResult) {
    MakeBar();
    ClickAndUse(QStringLiteral("studyMaterialButton"), [&](QDialog& panel) {
        auto* choice = panel.findChild<QComboBox*>(QStringLiteral("studyMaterial"));
        choice->setCurrentIndex(choice->findText(QStringLiteral("3D Printed ABS")));
        Accept(panel, {{"youngModulus", 2000.0}, {"yieldStrength", 30.0}}); // Where the library has none
    });
    ClickAndUse(QStringLiteral("studyPrintingButton"), [&](QDialog& panel) {
        const auto shown = [&panel](const char* name) { return !panel.findChild<QWidget*>(QString::fromLatin1(name))->isHidden(); };
        EXPECT_EQ(panel.findChild<QComboBox*>(QStringLiteral("layerValues"))->currentText(), "ABS");
        EXPECT_NEAR(panel.findChild<QDoubleSpinBox*>(QStringLiteral("layerStrength"))->value(), 89.0, 1.0e-6);
        EXPECT_FALSE(shown("infillPattern"));
        EXPECT_FALSE(shown("printUpX"));
        panel.findChild<QDoubleSpinBox*>(QStringLiteral("infill"))->setValue(20.0);
        EXPECT_TRUE(shown("infillPattern"));
        panel.findChild<QCheckBox*>(QStringLiteral("printed"))->setChecked(false);
        EXPECT_FALSE(shown("infill"));
        panel.findChild<QCheckBox*>(QStringLiteral("printed"))->setChecked(true);
        Accept(panel, {{"printUp", 0}, {"infillPattern", 4}, {"printWall", 1.2}});
    });
    EXPECT_TRUE(Error().empty()) << Error();
    auto* row = Row("3D printed, 20 % infill");
    ASSERT_NE(row, nullptr);
    EXPECT_FALSE(row->icon(0).isNull());
    EXPECT_TRUE(row->toolTip(0).contains("(1, 0, 0)")) << row->toolTip(0).toStdString();
    ClickAndUse(QStringLiteral("studyPrintingButton"), [&](QDialog& panel) {
        EXPECT_EQ(panel.findChild<QComboBox*>(QStringLiteral("infillPattern"))->currentIndex(), 4);
        EXPECT_NEAR(panel.findChild<QDoubleSpinBox*>(QStringLiteral("printWall"))->value(), 1.2, 1.0e-9);
        Accept(panel, {});
    });
    if (spark3d::simulation::SolverIsInstalled()) {
        Click(QStringLiteral("solveButton"));
        EXPECT_NE(Error().find("layers would come apart"), std::string::npos) << Error();
        EXPECT_GE(Choice("resultChoice").findText(QStringLiteral("Load between layers")), 0);
    }
    ClickAndUse(QStringLiteral("studyPrintingButton"), [&](QDialog& panel) {
        panel.findChild<QCheckBox*>(QStringLiteral("printed"))->setChecked(false);
        Accept(panel, {});
    });
    EXPECT_EQ(Row("3D printed, 20 % infill"), nullptr);
}

TEST_F(DesktopSimulationTest, AWarpingStudyShowsThePartOnAndOffTheBed) {
    MakeBar();
    ClickAndUse(QStringLiteral("editStudyButton"), [&](QDialog& panel) {
        auto* kind = panel.findChild<QComboBox*>(QStringLiteral("studyKind"));
        kind->setCurrentIndex(kind->findText(QStringLiteral("Warping in 3D printing")));
        Accept(panel, {});
    });
    ClickAndUse(QStringLiteral("studyMaterialButton"), [&](QDialog& panel) {
        auto* choice = panel.findChild<QComboBox*>(QStringLiteral("studyMaterial"));
        choice->setCurrentIndex(choice->findText(QStringLiteral("My own values")));
        panel.findChild<QLineEdit*>(QStringLiteral("materialName"))->setText(QStringLiteral("ABS"));
        Accept(panel, {{"youngModulus", 2000.0}, {"poissonRatio", 0.35}, {"density", 1040.0}, {"yieldStrength", 40.0}, {"expansion", 90.0}});
    });
    ClickAndUse(QStringLiteral("studyPrintingButton"), [&](QDialog& panel) {
        EXPECT_NEAR(panel.findChild<QDoubleSpinBox*>(QStringLiteral("plasticSets"))->value(), 105.0, 1.0e-9);
        EXPECT_EQ(panel.findChild<QComboBox*>(QStringLiteral("layerValues"))->currentText(), "ABS");
        EXPECT_FALSE(panel.findChild<QDoubleSpinBox*>(QStringLiteral("bedGrip"))->isHidden());
        Accept(panel, {{"printAir", 60.0}});
    });
    EXPECT_TRUE(Error().empty()) << Error();
    if (!spark3d::simulation::SolverIsInstalled()) {
        GTEST_SKIP() << "CalculiX is not installed";
    }
    ClickAndAccept(QStringLiteral("meshSettingsButton"), {{"automaticSize", 0}, {"elementSize", 5.0}});
    Click(QStringLiteral("solveButton"));
    EXPECT_TRUE(Error().empty()) << Error();
    EXPECT_EQ(Choice("resultChoice").currentText(), "Displacement");
    EXPECT_EQ(Choice("resultStepChoice").count(), 2);
}

TEST_F(DesktopSimulationTest, APrintedPartGetsABetterDirectionMoreInfillAndAFileForTheSlicer) {
    MakeBar();
    Click(QStringLiteral("printDirectionButton"));
    EXPECT_FALSE(Error().empty()); // Not printed yet
    ClickAndUse(QStringLiteral("studyMaterialButton"), [&](QDialog& panel) {
        auto* choice = panel.findChild<QComboBox*>(QStringLiteral("studyMaterial"));
        choice->setCurrentIndex(choice->findText(QStringLiteral("My own values")));
        Accept(panel, {{"youngModulus", 2500.0}, {"poissonRatio", 0.35}, {"density", 1240.0}, {"yieldStrength", 50.0}});
    });
    ClickAndUse(QStringLiteral("studyPrintingButton"), [&](QDialog& panel) { Accept(panel, {{"printUp", 0}, {"infill", 15.0}}); });
    Click(QStringLiteral("printDirectionButton"));
    EXPECT_FALSE(Error().empty()); // Not solved yet

    const QTemporaryDir place;
    const QString file = place.filePath(QStringLiteral("part.3mf"));
    QTimer::singleShot(0, [&]() {
        auto* panel = OpenDialog();
        ASSERT_NE(panel, nullptr);
        QTimer::singleShot(0, [&]() {
            auto* chooser = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
            ASSERT_NE(chooser, nullptr);
            NameFile(*chooser, file);
            QMetaObject::invokeMethod(chooser, "accept");
        });
        Accept(*panel, {{"slicer", 1}});
    });
    Click(QStringLiteral("slicerFileButton"));
    EXPECT_GT(QFileInfo(file).size(), 500) << Error();

    if (!spark3d::simulation::SolverIsInstalled()) {
        GTEST_SKIP() << "CalculiX is not installed";
    }
    Click(QStringLiteral("solveButton"));
    ClickAndUse(QStringLiteral("printDirectionButton"), [&](QDialog& panel) {
        auto* choice = panel.findChild<QComboBox*>(QStringLiteral("printDirection"));
        EXPECT_EQ(choice->count(), 6);
        EXPECT_TRUE(choice->itemText(5).contains("X up")) << choice->itemText(5).toStdString(); // The layers would be torn apart.
        Accept(panel, {});
    });
    ClickAndUse(QStringLiteral("reinforceButton"), [&](QDialog& panel) { 
        panel.findChild<QCheckBox*>(QStringLiteral("thickerWalls"))->setChecked(false);
        Accept(panel, {{"safety", 3.0}, {"densest", 60.0}});
    });
    EXPECT_NE(Row("3D printed, 15 % infill and more"), nullptr) << status << Error();
    ASSERT_NE(Row("Results"), nullptr);
    ClickAndUse(QStringLiteral("studyPrintingButton"), [&](QDialog& panel) {
        panel.findChild<QCheckBox*>(QStringLiteral("keepDenser"))->setChecked(false);
        Accept(panel, {});
    });
    EXPECT_NE(Row("3D printed, 15 % infill"), nullptr);
}

TEST_F(DesktopSimulationTest, PanelsRefuseWhatCannotWork) {
    ClickAndAccept(QStringLiteral("newStudyButton"));
    Select(Face(body, up));
    ClickAndAccept(QStringLiteral("forceLoadButton"), {{"magnitude", 0.0}});
    EXPECT_EQ(Error(), "Enter a size other than 0.");
    Select(Face(body, up));
    ClickAndAccept(QStringLiteral("pinSupportButton"));
    EXPECT_NE(Error().find("round faces"), std::string::npos) << Error();
    Select(Face(body, up));
    ClickAndAccept(QStringLiteral("displacementSupportButton"));
    EXPECT_NE(Error().find("at least one axis"), std::string::npos) << Error();
    EXPECT_EQ(Row("Study 1")->childCount(), 1);
}

/// A second bar that lies on the first one.
class DesktopStudyPartsTest : public DesktopSimulationTest {
protected:
    DesktopStudyPartsTest() {
        upper = AddBox(100, 10, 5, {0, 0, 10});
        Select(body);
        Select(upper, true);
        ClickAndAccept(QStringLiteral("newStudyButton"));
        EXPECT_TRUE(Error().empty()) << Error();
    }

    std::string upper;
};

TEST_F(DesktopStudyPartsTest, SeveralBodiesHaveTheirMaterialsAndContacts) {
    auto* study = Row("Study 1");
    ASSERT_NE(study, nullptr);
    ASSERT_EQ(study->childCount(), 3); // Two materials and the contact
    EXPECT_EQ(study->child(2)->text(0), "Where parts touch: Glued");

    ClickAndUse(QStringLiteral("studyMaterialButton"), [](QDialog& dialog) {
        auto* part = dialog.findChild<QComboBox*>(QStringLiteral("materialPart"));
        auto* material = dialog.findChild<QComboBox*>(QStringLiteral("studyMaterial"));
        const QString first = material->currentText();
        part->setCurrentIndex(1);
        material->setCurrentIndex(material->findText(QStringLiteral("Aluminum 6061-T6")));
        part->setCurrentIndex(0);
        EXPECT_EQ(material->currentText(), first);
        part->setCurrentIndex(1);
        EXPECT_EQ(material->currentText(), "Aluminum 6061-T6");
        dialog.accept();
    });
    study = Row("Study 1");
    EXPECT_FALSE(study->child(0)->text(0).endsWith("Aluminum 6061-T6"));
    EXPECT_TRUE(study->child(1)->text(0).endsWith("Aluminum 6061-T6")) << study->child(1)->text(0).toStdString();
}

TEST_F(DesktopStudyPartsTest, APairCanHaveAnotherContact) {
    ClickAndUse(QStringLiteral("contactsButton"), [](QDialog& dialog) {
        auto* between = dialog.findChild<QComboBox*>(QStringLiteral("contactBetween"));
        auto* kind = dialog.findChild<QComboBox*>(QStringLiteral("contactKind"));
        ASSERT_EQ(between->count(), 2);
        between->setCurrentIndex(1);
        EXPECT_EQ(kind->currentText(), "Like all parts that touch");
        kind->setCurrentIndex(kind->findText(QStringLiteral("Touching")));
        dialog.findChild<QDoubleSpinBox*>(QStringLiteral("contactFriction"))->setValue(0.2);
        between->setCurrentIndex(0);
        EXPECT_EQ(kind->currentText(), "Glued");
        dialog.accept();
    });
    auto* study = Row("Study 1");
    ASSERT_EQ(study->childCount(), 4);
    EXPECT_TRUE(study->child(3)->text(0).endsWith("Touching")) << study->child(3)->text(0).toStdString();
    EXPECT_TRUE(study->child(3)->toolTip(0).contains("0.2")) << study->child(3)->toolTip(0).toStdString();
}

TEST_F(DesktopStudyPartsTest, FacesOfBothBodiesCanBePicked) {
    AddOn(QStringLiteral("fixedSupportButton"), Face(body, {-1, 0, 0}));
    AddOn(QStringLiteral("forceLoadButton"), Face(upper, up));
    EXPECT_NE(Row("Fixed 1"), nullptr);
    EXPECT_NE(Row("Force 1"), nullptr);
    EXPECT_EQ(Row("Force 1")->toolTip(0).indexOf("no longer"), -1);
    // The body leaves the study, and its load has no face any more.
    ClickAndUse(QStringLiteral("editStudyButton"), [&](QDialog& dialog) {
        Select(body);
        dialog.accept();
    });
    EXPECT_EQ(Row("Study 1")->childCount(), 3);
}

TEST_F(DesktopStudyPartsTest, AFlowIsAboutOneBody) {
    ClickAndAccept(QStringLiteral("editStudyButton"), {{"studyKind", 5}});
    EXPECT_NE(Error().find("one body"), std::string::npos) << Error();
}

TEST_F(DesktopSimulationTest, ContactsNeedASecondBody) {
    ClickAndAccept(QStringLiteral("newStudyButton"));
    Click(QStringLiteral("contactsButton"));
    EXPECT_NE(Error().find("one body only"), std::string::npos) << Error();
}

TEST_F(DesktopSimulationTest, SaysWhatIsMissing) {
    ClickAndAccept(QStringLiteral("newStudyButton"));
    Click(QStringLiteral("solveButton"));
    EXPECT_FALSE(Error().empty());
    EXPECT_FALSE(Button("showResultsButton").isEnabled());
}

TEST_F(DesktopSimulationTest, UndoWorksOnTheStudiesWhileTheTabIsOpen) {
    MakeBar();
    Run("edit.undo");
    EXPECT_EQ(Row("Force 1"), nullptr);
    EXPECT_NE(Row("Fixed 1"), nullptr);
    Run("edit.redo");
    EXPECT_NE(Row("Force 1"), nullptr);
    EXPECT_EQ(session.ListFeatures().size(), 1U);
    OpenTab(QStringLiteral("3D Model"));
    Run("edit.undo");
    EXPECT_TRUE(session.ListFeatures().empty());
    EXPECT_NE(Row("Force 1"), nullptr); // Kept, with a warning that its face is gone
}

TEST_F(DesktopSimulationTest, CopyAndDelete) {
    MakeBar();
    Click(QStringLiteral("copyStudyButton"));
    ASSERT_NE(Row("Study 2"), nullptr);
    EXPECT_EQ(Row("Study 2")->childCount(), 3);
    Click(QStringLiteral("deleteStudyButton"));
    EXPECT_EQ(Row("Study 2"), nullptr);
    EXPECT_NE(Row("Study 1"), nullptr);
}

TEST_F(DesktopSimulationTest, StudiesAreSavedInTheDocument) {
    MakeBar();
    const QString path = folder.filePath(QStringLiteral("bar.SPARK"));
    PickFile(path);
    Run("file.save");
    ASSERT_TRUE(QFile::exists(path)) << status << Error();
    EXPECT_FALSE(workspace.IsModified());
    ClickAndAccept(QStringLiteral("meshSettingsButton"), {{"automaticSize", 0}, {"elementSize", 4.0}});
    EXPECT_TRUE(workspace.IsModified());
    Run("edit.undo");
    EXPECT_FALSE(workspace.IsModified());

    DocumentSession otherSession;
    DesktopWorkspace other{otherSession};
    ASSERT_TRUE(other.OpenFile(path));
    const auto* browser = other.findChild<QTreeWidget*>(QStringLiteral("modelBrowser"));
    EXPECT_EQ(browser->findItems(QStringLiteral("Force 1"), Qt::MatchExactly | Qt::MatchRecursive).size(), 1);
    EXPECT_FALSE(other.IsModified());
}

TEST_F(DesktopSimulationTest, MaterialFromTheListOrFromADataSheet) {
    ClickAndAccept(QStringLiteral("newStudyButton"));
    EXPECT_NE(Row("Steel, Mild (A36)"), nullptr) << "a document without a material starts with steel";
    int own = 0;
    ClickAndUse(QStringLiteral("studyMaterialButton"), [&](QDialog& panel) {
        auto* choice = panel.findChild<QComboBox*>(QStringLiteral("studyMaterial"));
        EXPECT_EQ(choice->currentText(), "Steel, Mild (A36)");
        own = choice->count() - 1;
        EXPECT_GT(own, 600);
        choice->setEditText(QStringLiteral("no such material"));
        panel.accept();
        EXPECT_EQ(panel.result(), 0) << "still open";
        choice->setEditText(QStringLiteral("aluminum 6061-t6"));
        panel.accept();
    });
    EXPECT_NE(Row("Aluminum 6061-T6"), nullptr);
    ClickAndUse(QStringLiteral("studyMaterialButton"), [&](QDialog& panel) {
        panel.findChild<QComboBox*>(QStringLiteral("studyMaterial"))->setCurrentIndex(own);
        panel.findChild<QLineEdit*>(QStringLiteral("materialName"))->setText(QStringLiteral("Test Alloy"));
        Accept(panel, {{"youngModulus", 123456.0}});
    });
    EXPECT_NE(Row("Test Alloy"), nullptr);
    ClickAndUse(QStringLiteral("studyMaterialButton"), [&](QDialog& panel) {
        EXPECT_EQ(panel.findChild<QComboBox*>(QStringLiteral("studyMaterial"))->currentIndex(), own);
        EXPECT_DOUBLE_EQ(panel.findChild<QDoubleSpinBox*>(QStringLiteral("youngModulus"))->value(), 123456.0);
        panel.reject();
    });
}

TEST_F(DesktopSimulationTest, ValuesThatTheLibraryLacksCanBeTyped) {
    const auto& library = spark3d::materials::Library();
    const auto lacking = std::find_if(library.begin(), library.end(), [](const auto& m) { return m.youngsModulus && !m.conductivity && !m.note.empty(); });
    ASSERT_NE(lacking, library.end());
    const auto name = QString::fromStdString(lacking->name);
    ClickAndAccept(QStringLiteral("newStudyButton"));
    ClickAndUse(QStringLiteral("studyMaterialButton"), [&](QDialog& panel) {
        auto* choice = panel.findChild<QComboBox*>(QStringLiteral("studyMaterial"));
        choice->setCurrentIndex(choice->findText(name));
        EXPECT_FALSE(panel.findChild<QDoubleSpinBox*>(QStringLiteral("youngModulus"))->isEnabled());
        EXPECT_TRUE(panel.findChild<QLabel*>(QStringLiteral("materialNote"))->text().contains(QString::fromStdString(lacking->note)));
        EXPECT_TRUE(panel.findChild<QDoubleSpinBox*>(QStringLiteral("conductivity"))->isEnabled());
        Accept(panel, {{"conductivity", 50.0}});
    });
    ClickAndUse(QStringLiteral("studyMaterialButton"), [&](QDialog& panel) {
        EXPECT_EQ(panel.findChild<QComboBox*>(QStringLiteral("studyMaterial"))->currentText(), name);
        EXPECT_DOUBLE_EQ(panel.findChild<QDoubleSpinBox*>(QStringLiteral("conductivity"))->value(), 50.0);
        panel.reject();
    });
}

TEST_F(DesktopSimulationTest, FlowStudyHasAFluidAndItsOwnConditions) {
    ClickAndAccept(QStringLiteral("newStudyButton"), {{"studyKind", 5}});
    EXPECT_FALSE(Button("forceLoadButton").isEnabled());
    EXPECT_FALSE(Button("fixedSupportButton").isEnabled());
    EXPECT_FALSE(Button("studyMaterialButton").isEnabled());
    EXPECT_FALSE(Button("localSizeButton").isEnabled());
    EXPECT_NE(Row("Air"), nullptr);
    ClickAndAccept(QStringLiteral("fluidButton"), {{"fluid", 1}});
    EXPECT_NE(Row("Water"), nullptr);
    const int own = static_cast<int>(spark3d::simulation::FluidLibrary().size());
    ClickAndAccept(QStringLiteral("fluidButton"), {{"fluid", own}, {"viscosity", 0.0}});
    EXPECT_NE(Error().find("greater than 0"), std::string::npos) << Error();

    ClickAndAccept(QStringLiteral("windButton"), {{"magnitude", -3.0}});
    EXPECT_EQ(Error(), "The size must be greater than 0.");
    AddOn(QStringLiteral("flowPressureButton"), Face(body, {-1, 0, 0}), {{"magnitude", 0.0}}); // An open end
    ASSERT_NE(Row("Flow Pressure 1"), nullptr);
    EXPECT_FALSE(Row("Flow Pressure 1")->icon(0).isNull());
    Click(QStringLiteral("solveButton"));
    EXPECT_FALSE(Error().empty()); // Nothing moves the fluid.

    ClickAndAccept(QStringLiteral("newStudyButton"));
    EXPECT_FALSE(Button("fluidButton").isEnabled());
    EXPECT_FALSE(Button("windButton").isEnabled());
}

/// Tests that run CalculiX and draw what it finds.
class DesktopSolveTest : public DesktopSimulationTest {
protected:
    void SetUp() override {
        if (!spark3d::simulation::SolverIsInstalled()) {
            GTEST_SKIP() << "CalculiX is not installed";
        }
        view = new spark3d::viewport::ViewportWidget;
        workspace.AttachViewport(view);
        workspace.show();
    }

    spark3d::viewport::ViewportWidget* view = nullptr; // Owned by the workspace
};

TEST_F(DesktopSolveTest, ANewStudyTakesTheBodiesThatAreClicked) {
    AddBox(10, 10, 40, {45, 0, 10});
    workspace.Select({});
    ClickAndUse(QStringLiteral("newStudyButton"), [&](QDialog& panel) {
        EXPECT_EQ(view->CurrentSelectionFilter(), spark3d::viewport::SelectionFilter::Bodies);
        panel.reject();
    });
}

TEST_F(DesktopSolveTest, ShowsTheResultOnTheModel) {
    MakeBar();
    EXPECT_FALSE(view->HasResult());
    Click(QStringLiteral("solveButton"));
    ASSERT_TRUE(Error().empty()) << Error();
    EXPECT_TRUE(view->HasResult());
    EXPECT_EQ(Choice("resultChoice").currentText(), "Von Mises stress");
    EXPECT_NE(Row("Results"), nullptr);

    Button("showResultsButton").click();
    EXPECT_FALSE(view->HasResult());
    Button("showResultsButton").click();
    EXPECT_TRUE(view->HasResult());
    OpenTab(QStringLiteral("3D Model"));
    EXPECT_FALSE(view->HasResult());
    OpenTab(QStringLiteral("Simulate"));
    EXPECT_TRUE(view->HasResult());
}

TEST_F(DesktopSolveTest, SeveralPartsShowTheirForcesAndCanBeSeenAlone) {
    const auto upper = AddBox(100, 10, 5, {0, 0, 10});
    Select(body);
    Select(upper, true);
    ClickAndAccept(QStringLiteral("newStudyButton"));
    AddOn(QStringLiteral("fixedSupportButton"), Face(body, {0, 0, -1}));
    AddOn(QStringLiteral("forceLoadButton"), Face(upper, up), {{"magnitude", 100.0}});
    Click(QStringLiteral("solveButton"));
    ASSERT_TRUE(Error().empty()) << Error();
    EXPECT_TRUE(view->HasResult());
    auto* contact = Row("Where parts touch: Glued");
    ASSERT_NE(contact, nullptr);
    ASSERT_EQ(contact->childCount(), 1);
    EXPECT_TRUE(contact->child(0)->text(0).endsWith("100 N")) << contact->child(0)->text(0).toStdString();
    ASSERT_EQ(Choice("resultPartChoice").count(), 3);
    Choice("resultPartChoice").setCurrentIndex(2);
    emit Choice("resultPartChoice").activated(2);
    EXPECT_TRUE(view->HasResult());
}

TEST_F(DesktopSolveTest, AWeldedPostHoldsOnlyAtItsWelds) {
    namespace param = spark3d::document::param;
    const auto post = AddBox(10, 10, 40, {45, 0, 10});
    FeatureNode f;
    f.type = FeatureType::Weld;
    f.name = "Bead";
    f.text = "E7018";
    f.targetBodyId = post;
    f.targetFaceIds = {Face(post, {1, 0, 0})};
    f.toolBodyId = body;
    f.toolFaceId = Face(body, up);
    f.parameters = {{param::kLeg, 3.0}, {param::kBothSides, 1.0}};
    ASSERT_TRUE(session.AddFeature(f).ok);
    const auto weld = session.ListFeatures().back().outputBodyId;
    Select(body);
    Select(post, true);
    ClickAndUse(QStringLiteral("newStudyButton"), [&](QDialog& panel) {
        auto* take = panel.findChild<QCheckBox*>(QStringLiteral("takeWelds"));
        ASSERT_NE(take, nullptr);
        EXPECT_FALSE(take->isHidden());
        EXPECT_TRUE(take->isChecked());
        auto* code = panel.findChild<QComboBox*>(QStringLiteral("weldCode"));
        EXPECT_TRUE(panel.findChild<QWidget*>(QStringLiteral("fillerStrength"))->isHidden());
        code->setCurrentIndex(1);
        EXPECT_FALSE(panel.findChild<QWidget*>(QStringLiteral("fillerStrength"))->isHidden());
        EXPECT_EQ(panel.findChild<QDoubleSpinBox*>(QStringLiteral("fillerStrength"))->value(), 482.0);
        take->setChecked(false);
        EXPECT_TRUE(code->isHidden());
        take->setChecked(true);
        Accept(panel, {});
    });
    AddOn(QStringLiteral("fixedSupportButton"), Face(body, {0, 0, -1}));
    AddOn(QStringLiteral("forceLoadButton"), Face(post, up), {{"magnitude", 848.5}, {"direction", 5}});
    Click(QStringLiteral("solveButton"));
    ASSERT_TRUE(Error().empty()) << Error();
    // Two welds of 10 mm with a throat of 2.12 mm: 20 MPa of the 216.9 MPa that AISC allows for E70, rounded up.
    auto* row = Row("Welds: 10 % used");
    ASSERT_NE(row, nullptr);
    EXPECT_EQ(row->childCount(), 1);
    EXPECT_FALSE(Button("weldStrengthButton").isHidden());
    EXPECT_LE(Button("weldStrengthButton").sizeHint().width(), Choice("resultPartChoice").sizeHint().width()) << "it makes the tab no wider";
    ClickAndUse(QStringLiteral("weldStrengthButton"), [](QDialog& window) {
        auto* table = window.findChild<QTableWidget*>(QStringLiteral("weldStrengthTable"));
        ASSERT_EQ(table->rowCount(), 1);
        EXPECT_EQ(table->item(0, 6)->text(), "10 %");
        window.reject();
    });
    EXPECT_TRUE(session.GetBodyShape(weld));
}

TEST_F(DesktopSolveTest, ABentBarShowsWhatStaysAfterTheLoad) {
    MakeBar();
    ClickAndAccept(QStringLiteral("editStudyButton"), {{"yields", 1}});
    AddOn(QStringLiteral("forceLoadButton"), Face(body, {1, 0, 0}), {{"magnitude", 500.0}, {"direction", 6}});
    Click(QStringLiteral("solveButton"));
    ASSERT_NE(Row("Results"), nullptr) << Error();
    ASSERT_EQ(Choice("resultStepChoice").count(), 2);
    EXPECT_EQ(Choice("resultStepChoice").itemText(1), "After the load is gone");
    EXPECT_GE(Choice("resultChoice").findText(QStringLiteral("Permanent stretch")), 0);
}

TEST_F(DesktopSolveTest, TwoStudiesCanBeCompared) {
    MakeBar();
    Click(QStringLiteral("solveButton"));
    Click(QStringLiteral("compareStudiesButton"));
    EXPECT_NE(Error().find("two studies"), std::string::npos) << Error();
    Click(QStringLiteral("solveButton")); // Takes the message away.

    Click(QStringLiteral("copyStudyButton"));
    AddOn(QStringLiteral("forceLoadButton"), Face(body, {1, 0, 0}), {{"magnitude", 100.0}, {"direction", 6}});
    Click(QStringLiteral("solveButton"));
    ASSERT_TRUE(Error().empty()) << Error();
    ClickAndUse(QStringLiteral("compareStudiesButton"), [](QDialog& dialog) {
        EXPECT_EQ(dialog.findChild<QComboBox*>(QStringLiteral("firstStudy"))->currentText(), "Study 1");
        EXPECT_EQ(dialog.findChild<QComboBox*>(QStringLiteral("secondStudy"))->currentText(), "Study 2");
        auto* pictures = dynamic_cast<spark3d::viewport::CompareView*>(dialog.findChild<QWidget*>(QStringLiteral("compareView")));
        ASSERT_NE(pictures, nullptr);
        EXPECT_TRUE(pictures->HasResult(0));
        EXPECT_TRUE(pictures->HasResult(1));
        const auto* table = dialog.findChild<QTableWidget*>(QStringLiteral("compareTable"));
        const auto rows = table->findItems(QStringLiteral("Largest movement"), Qt::MatchExactly);
        ASSERT_EQ(rows.size(), 1);
        EXPECT_EQ(table->item(rows.front()->row(), 3)->text(), "+100.0 %"); // Twice the force
        dialog.reject();
    });
}

TEST_F(DesktopSolveTest, LighterShapesCanBeAddedToTheDocument) {
    MakeBar();
    const auto before = session.ListBodies().size();
    bool seen = false;
    QTimer look; // The window opens after the calculation.
    QObject::connect(&look, &QTimer::timeout, &look, [&]() {
        auto* window = workspace.findChild<QDialog*>(QStringLiteral("shapesWindow"));
        if (seen || !window || !window->isVisible()) {
            return;
        }
        seen = true;
        auto* pictures = dynamic_cast<spark3d::viewport::CompareView*>(window->findChild<QWidget*>(QStringLiteral("shapesView")));
        EXPECT_TRUE(pictures && pictures->HasResult(0));
        EXPECT_EQ(window->findChild<QTableWidget*>(QStringLiteral("shapesTable"))->columnCount(), 3);
        auto* add = window->findChild<QPushButton*>(QStringLiteral("addShapeButton"));
        add->click();
        EXPECT_FALSE(add->isEnabled());
        window->reject();
    });
    look.start(100);
    ClickAndUse(QStringLiteral("lighterShapesButton"), [this](QDialog& panel) {
        EXPECT_TRUE(panel.findChild<QPushButton*>(QStringLiteral("okButton"))->isEnabled()) << "faces that stay as well are a choice";
        Accept(panel, {{"mostMaterial", 60.0}, {"shapeCount", 1}, {"shapeDetail", 0}, {"cutDirection", 2}});
    });
    EXPECT_TRUE(seen) << Error();
    EXPECT_EQ(session.ListBodies().size(), before + 1);
    EXPECT_TRUE(session.Undo().ok);
    EXPECT_EQ(session.ListBodies().size(), before);

    ClickAndAccept(QStringLiteral("newStudyButton"), {{"studyKind", 1}});
    Click(QStringLiteral("lighterShapesButton"));
    EXPECT_NE(Error().find("stress study"), std::string::npos) << Error();
}

TEST_F(DesktopSolveTest, AFallShowsItsMomentsAndItsForce) {
    ClickAndAccept(QStringLiteral("newStudyButton"), {{"studyKind", 7}});
    ClickAndAccept(QStringLiteral("impactButton"), {{"dropHeight", 1000.0}});
    EXPECT_NE(Row("Impact 1"), nullptr) << Error();
    Click(QStringLiteral("solveButton"));
    ASSERT_NE(Row("Results"), nullptr) << Error();
    auto* moments = workspace.findChild<QComboBox*>(QStringLiteral("resultStepChoice"));
    EXPECT_GT(moments->count(), 10);
    ClickAndUse(QStringLiteral("forceCurveButton"), [](QDialog& window) {
        EXPECT_TRUE(window.findChild<QWidget*>(QStringLiteral("forceCurve")));
        EXPECT_TRUE(window.findChild<QLabel*>(QStringLiteral("forceCurveFacts"))->text().contains(QStringLiteral("Highest force")));
        window.reject();
    });
}

class DesktopCoolingTest : public DesktopSimulationTest {
protected:
    void SetUp() override { // Needs no other program
        view = new spark3d::viewport::ViewportWidget;
        workspace.AttachViewport(view);
        workspace.show();
    }

    void Choose(const char* name, int index) {
        auto& box = Choice(name);
        box.setCurrentIndex(index);
        emit box.activated(index);
    }

    spark3d::viewport::ViewportWidget* view = nullptr; // Owned by the workspace
};

TEST_F(DesktopCoolingTest, AFanCoolsAPartAndTheAirIsShown) {
    Select(body);
    ClickAndAccept(QStringLiteral("newStudyButton"), {{"studyKind", 8}});
    EXPECT_FALSE(Button("contactsButton").isEnabled());
    EXPECT_FALSE(Button("localSizeButton").isEnabled());
    ASSERT_TRUE(Button("fanButton").isEnabled());
    ClickAndAccept(QStringLiteral("heatSourceLoadButton"), {{"magnitude", 2.0}});
    ASSERT_TRUE(Error().empty()) << Error();
    ClickAndAccept(QStringLiteral("fluidButton"), {{"airTemperature", 30.0}, {"temperatureLimit", 60.0}});
    ASSERT_NE(Row("Air at 30 °C"), nullptr) << Error();
    ClickAndAccept(QStringLiteral("meshSettingsButton"), {{"elementSize", 5.0}});
    ASSERT_TRUE(Error().empty()) << Error();

    Click(QStringLiteral("solveButton"));
    ASSERT_NE(Row("Results"), nullptr) << Error();
    EXPECT_TRUE(QString::fromStdString(status).contains(QStringLiteral("The hottest part is"))) << status;
    const auto degrees = [this]() { return QLocale().toDouble(QString::fromStdString(status).section(QStringLiteral(" with "), 1).section(QLatin1Char(' '), 0, 0)); };
    const double still = degrees();
    EXPECT_GT(still, 35.0);
    EXPECT_TRUE(view->HasResult());

    auto& quantity = Choice("resultChoice");
    auto& place = Choice("flowViewChoice");
    EXPECT_EQ(place.currentIndex(), 1);
    EXPECT_EQ(place.itemText(1), QStringLiteral("Parts"));
    for (int i = 0; i < place.count(); ++i) {
        Choose("flowViewChoice", i);
        EXPECT_TRUE(view->HasResult()) << i;
        EXPECT_EQ(quantity.currentIndex() == 0, i == 1) << i;
    }
    Choose("resultChoice", 2); // The speed, still in the last cut
    EXPECT_EQ(place.currentIndex(), place.count() - 1);
    Choose("resultChoice", 0);
    EXPECT_EQ(place.currentIndex(), 1);

    // The same study again stays as it is, to be compared with the one below.
    Click(QStringLiteral("copyStudyButton"));
    ASSERT_NE(Row("Study 2"), nullptr) << Error();

    // Air along the bar, from a fan in front of its end
    ClickAndAccept(QStringLiteral("fanButton"), {{"fanDiameter", 20.0}, {"fanX", -10.0}, {"fanY", 5.0}, {"fanZ", 5.0}, {"magnitude", 10.0}, {"direction", 0}});
    ASSERT_NE(Row("Fan 1"), nullptr) << Error();
    Click(QStringLiteral("solveButton"));
    ASSERT_NE(Row("Results"), nullptr) << Error();
    EXPECT_GT(degrees(), 30.0);
    EXPECT_LT(degrees(), still - 5.0);
    ClickAndUse(QStringLiteral("compareStudiesButton"), [](QDialog& window) {
        EXPECT_EQ(window.findChild<QComboBox*>(QStringLiteral("comparedQuantity"))->count(), 1); // Only the parts
        EXPECT_GT(window.findChild<QTableWidget*>(QStringLiteral("compareTable"))->rowCount(), 0);
        window.reject();
    });
}

TEST_F(DesktopCoolingTest, AFanGoesOnTheWallThatIsClicked) {
    Select(body);
    ClickAndAccept(QStringLiteral("newStudyButton"), {{"studyKind", 8}});
    Select(Face(body, {1, 0, 0}));
    ClickAndUse(QStringLiteral("fanButton"), [](QDialog& panel) {
        const auto number = [&panel](const char* name) { return panel.findChild<QDoubleSpinBox*>(QString::fromLatin1(name))->value(); };
        EXPECT_NEAR(number("fanDiameter"), 10.0, 1e-3);
        EXPECT_NEAR(number("fanX"), 100.0, 1e-3);
        EXPECT_NEAR(number("fanY"), 5.0, 1e-3);
        EXPECT_NEAR(number("fanZ"), 5.0, 1e-3);
        EXPECT_EQ(panel.findChild<QComboBox*>(QStringLiteral("direction"))->currentIndex(), 1); // To -X, into the bar
        panel.accept();
    });
    EXPECT_NE(Row("Fan 1"), nullptr) << Error();

    // On the edge of a round hole through the bar
    FeatureNode drill;
    drill.type = FeatureType::Cylinder;
    drill.origin = {50.0, 5.0, -5.0};
    drill.parameters = {{"radius", 3.0}, {"height", 30.0}};
    const auto pin = session.AddFeature(drill);
    ASSERT_TRUE(pin.ok) << pin.error;
    FeatureNode cut;
    cut.type = FeatureType::CombineBodies;
    cut.targetBodyId = body;
    cut.toolBodyIds = {pin.affectedBodyIds.at(0)};
    cut.booleanOp = spark3d::kernel::BooleanOp::Cut;
    ASSERT_TRUE(session.AddFeature(cut).ok);
    workspace.RefreshFromDocument();
    const auto edges = session.ListEdges(body);
    const auto rim = std::ranges::find_if(edges, [](const auto& e) { return e.info.curveType == spark3d::kernel::EdgeCurveType::Circle && e.info.center.z > 9.0; });
    ASSERT_NE(rim, edges.end());
    Select(rim->id);
    ClickAndUse(QStringLiteral("fanButton"), [](QDialog& panel) {
        const auto number = [&panel](const char* name) { return panel.findChild<QDoubleSpinBox*>(QString::fromLatin1(name))->value(); };
        EXPECT_NEAR(number("fanDiameter"), 6.0, 1e-3);
        EXPECT_NEAR(number("fanX"), 50.0, 1e-3);
        EXPECT_NEAR(number("fanZ"), 10.0, 1e-3);
        EXPECT_EQ(panel.findChild<QComboBox*>(QStringLiteral("direction"))->currentIndex(), 5); // Down, into the bar
        panel.accept();
    });
}

TEST_F(DesktopSolveTest, ChangesMakeTheResultOutOfDate) {
    MakeBar();
    Click(QStringLiteral("solveButton"));
    ASSERT_NE(Row("Results"), nullptr) << Error();
    AddOn(QStringLiteral("pressureLoadButton"), Face(body, up));
    EXPECT_NE(Row("Results (out of date)"), nullptr);
    Run("edit.undo");
    EXPECT_NE(Row("Results"), nullptr);

    // A changed body no longer has the shape that the colors belong to.
    AddOn(QStringLiteral("filletButton"), session.ListEdges(body).front().id, {{"radius", 1.0}});
    EXPECT_NE(Row("Results (out of date)"), nullptr);
    EXPECT_FALSE(view->HasResult());
}

TEST_F(DesktopSolveTest, VibrationOffersItsShapes) {
    ClickAndAccept(QStringLiteral("newStudyButton"), {{"studyKind", 1}});
    AddOn(QStringLiteral("fixedSupportButton"), Face(body, {-1, 0, 0}));
    Click(QStringLiteral("solveButton"));
    ASSERT_NE(Row("Results"), nullptr) << Error();
    EXPECT_EQ(Choice("resultStepChoice").count(), 6);
    EXPECT_TRUE(Choice("resultStepChoice").currentText().contains("Hz"));
    Button("animateButton").click();
    QTest::qWait(200);
    EXPECT_TRUE(view->HasResult());
    Button("animateButton").click();
}

/// Tests that run OpenFOAM and draw what it finds.
class DesktopFlowTest : public DesktopSolveTest {
protected:
    void SetUp() override {
        if (!spark3d::simulation::FlowSolverIsInstalled()) {
            GTEST_SKIP() << "OpenFOAM is not installed";
        }
        view = new spark3d::viewport::ViewportWidget;
        workspace.AttachViewport(view);
        workspace.show();
    }

    void Show(int place) {
        auto& box = Choice("flowViewChoice");
        box.setCurrentIndex(place);
        emit box.activated(place);
    }
};

TEST_F(DesktopFlowTest, ShowsTheFlowThroughABody) {
    // The bar has no holes, so it is the fluid itself.
    ClickAndAccept(QStringLiteral("newStudyButton"), {{"studyKind", 5}});
    AddOn(QStringLiteral("flowSpeedButton"), Face(body, {-1, 0, 0}), {{"magnitude", 0.02}});
    AddOn(QStringLiteral("flowPressureButton"), Face(body, {1, 0, 0}));
    ClickAndAccept(QStringLiteral("meshSettingsButton"), {{"automaticSize", 0}, {"elementSize", 3.0}});
    Click(QStringLiteral("solveButton"));
    ASSERT_NE(Row("Results"), nullptr) << Error();
    EXPECT_TRUE(view->HasResult());
    EXPECT_TRUE(Choice("resultScaleChoice").isHidden());
    EXPECT_FALSE(Choice("flowViewChoice").isHidden());
    EXPECT_EQ(Choice("resultChoice").currentText(), "Speed");
    Show(1); // Walls
    EXPECT_EQ(Choice("resultChoice").currentText(), "Pressure");
    EXPECT_TRUE(view->HasResult());
    for (const int cut : {2, 3, 4}) {
        Show(cut);
        EXPECT_TRUE(view->HasResult()) << cut;
    }
    workspace.findChild<QSlider*>(QStringLiteral("flowCutSlider"))->setValue(20);
    EXPECT_TRUE(view->HasResult());
    const QByteArray page = Export(QStringLiteral("reportButton"), QStringLiteral("flow.html"));
    EXPECT_TRUE(page.contains("Flow Speed 1"));
    EXPECT_TRUE(page.contains("OpenFOAM"));
}

TEST_F(DesktopSolveTest, ReportIsAWebPageOrAPdf) {
    MakeBar();
    Click(QStringLiteral("solveButton"));
    ASSERT_NE(Row("Results"), nullptr) << Error();
    const QByteArray page = Export(QStringLiteral("reportButton"), QStringLiteral("report.html"));
    EXPECT_TRUE(page.contains("Force 1"));
    const bool pictures = !view->Picture().isNull(); // Not without a display
    EXPECT_EQ(page.contains("data:image/png;base64,"), pictures);
    const QByteArray pdf = Export(QStringLiteral("reportButton"), QStringLiteral("report.pdf"));
    EXPECT_TRUE(pdf.startsWith("%PDF"));
    EXPECT_EQ(pdf.contains("/Subtype /Image"), pictures);
    EXPECT_TRUE(view->HasResult());
}

} // namespace
