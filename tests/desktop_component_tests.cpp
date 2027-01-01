#include "desktop_test_fixture.hpp"
#include "document_exports.hpp"
#include "spark3d/document/point_clouds.hpp"
#include "spark3d/document/bom_settings.hpp"
#include "spark3d/document/clearance_settings.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/package/package.hpp"
#include "spark3d/viewport/measurement.hpp"

#include <QLayout>
#include <QLineEdit>
#include <QScrollArea>
#include <QListWidget>
#include <QMouseEvent>
#include <QTreeWidget>

namespace {

class DesktopComponentTest : public DesktopWorkspaceTest {
protected:
    /// Saves a block as a document of its own.
    QString SaveBlock(const char* name, double height) {
        DocumentSession part;
        FeatureNode f;
        f.type = FeatureType::Box;
        f.parameters = {{"dx", 40}, {"dy", 30}, {"dz", height}};
        EXPECT_TRUE(part.AddFeature(f).ok);
        const QString path = folder.filePath(QString::fromLatin1(name) + QStringLiteral(".SPARK"));
        EXPECT_TRUE(spark3d::document::SaveDocument(part.ExportState(), path.toStdString()).ok);
        return path;
    }

    /// Clicks Place, picks the file, and enters `values` into the panel that follows.
    void Place(const QString& file, const std::map<QString, double>& values = {}) {
        QTimer::singleShot(0, [this, file, values]() {
            auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
            ASSERT_NE(dialog, nullptr) << status;
            NameFile(*dialog, file);
            WhenPanelOpens([this, values](QDialog& panel) { Accept(panel, values); });
            static_cast<QDialog*>(dialog)->accept();
        });
        Click(QStringLiteral("placeButton"));
    }

    void WhenPanelOpens(const std::function<void(QDialog&)>& use, int tries = 200) {
        QTimer::singleShot(10, [this, use, tries]() {
            auto* panel = OpenDialog();
            if (panel && panel->objectName() == QStringLiteral("commandPanel")) {
                use(*panel);
            } else if (tries > 0) {
                WhenPanelOpens(use, tries - 1);
            } else {
                ADD_FAILURE() << "no panel: " << status;
            }
        });
    }
};

TEST_F(DesktopComponentTest, PartsOnAnotherComputerAreAskedAboutOnce) {
    using namespace spark3d;
    DocumentSession assembly;
    FeatureNode placed;
    placed.type = FeatureType::Component;
    placed.componentFile = "//server/parts/block.SPARK";
    placed.component = std::make_shared<const document::ComponentPart>();
    auto state = assembly.ExportState();
    placed.id = "feature_1";
    placed.outputBodyId = "body_1";
    placed.name = "block:1";
    state.features = {placed, placed};
    state.features[1].id = "feature_2";
    state.features[1].outputBodyId = "body_2";
    const auto text = document::SerializeDocument(state);
    ASSERT_TRUE(text.ok) << text.error;
    const package::Entry entry{std::string(package::kDocumentEntry), text.value};
    const QString file = folder.filePath(QStringLiteral("press.SPARK"));
    QFile out(file);
    ASSERT_TRUE(out.open(QIODevice::WriteOnly));
    out.write(QByteArray::fromStdString(package::Write({&entry, 1}).value()));
    out.close();
    static_cast<void>(SaveBlock("block", 10)); // Beside the assembly

    QString question;
    QTimer::singleShot(0, [&question]() {
        auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
        ASSERT_NE(box, nullptr);
        question = box->text();
        box->button(QMessageBox::No)->click();
    });
    ASSERT_TRUE(workspace.OpenFile(file)) << Error();
    EXPECT_TRUE(question.contains(QStringLiteral("\"server\""))) << question.toStdString();
    ASSERT_EQ(session.ListFeatures().size(), 2u);
    EXPECT_EQ(session.ListFeatures()[1].componentFile, document::ComponentFileName(folder.filePath(QStringLiteral("block.SPARK")).toStdString()));
    EXPECT_EQ(session.ListBodies().size(), 2u) << Error();
    ASSERT_TRUE(workspace.OpenFile(file)) << "and nothing is asked again: " << Error();
}

TEST_F(DesktopComponentTest, PartsArePlacedFromTheirFiles) {
    const QString block = SaveBlock("block", 10);
    Place(block);
    ExpectAdded(FeatureType::Component, 1);
    Place(block, {{"y", 100}, {"turnZ", 90}});
    ExpectAdded(FeatureType::Component, 2);

    const auto features = session.ListFeatures();
    EXPECT_EQ(features[0].name, "block:1");
    EXPECT_EQ(features[1].name, "block:2");
    EXPECT_EQ(features[0].parameters.at("grounded"), 1.0);
    EXPECT_EQ(features[1].parameters.at("grounded"), 0.0);
    const auto bodies = session.ListBodies();
    EXPECT_NEAR(bodies[0].bounds.min.x, 0.0, 1e-3);
    EXPECT_NEAR(bodies[1].bounds.max.y, 140.0, 1e-3);
    EXPECT_NEAR(bodies[1].bounds.SizeX(), 30.0, 1e-3);
    ASSERT_NE(Row("block:2"), nullptr);
}

TEST_F(DesktopComponentTest, PlusPlacesTheSamePartAgain) {
    const QString block = SaveBlock("block", 10);
    QTimer::singleShot(0, [&]() {
        auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
        ASSERT_NE(dialog, nullptr);
        NameFile(*dialog, block);
        WhenPanelOpens([this](QDialog& panel) {
            auto* plus = panel.findChild<QPushButton*>(QStringLiteral("repeatButton"));
            ASSERT_NE(plus, nullptr);
            WhenPanelOpens([this](QDialog& next) { Accept(next); }); // Without another file dialog
            plus->click();
        });
        static_cast<QDialog*>(dialog)->accept();
    });
    Click(QStringLiteral("placeButton"));
    for (int i = 0; i < 200 && session.ListFeatures().size() < 2; ++i) {
        QTest::qWait(10);
    }
    ASSERT_EQ(session.ListFeatures().size(), 2u) << status;
    EXPECT_GT(session.ListBodies()[1].bounds.min.x, session.ListBodies()[0].bounds.max.x);
}

TEST_F(DesktopComponentTest, ChangedPartFilesAreTakenOver) {
    Place(SaveBlock("block", 10));
    Click(QStringLiteral("updateComponentsButton"));
    EXPECT_EQ(status, "All parts are up to date.");
    QTest::qWait(20); // For another time stamp
    SaveBlock("block", 25);
    Click(QStringLiteral("updateComponentsButton"));
    EXPECT_NEAR(Volume(LastBody()), 40.0 * 30.0 * 25.0, 1e-6) << status;
}

TEST_F(DesktopComponentTest, AnAssemblySaysThatAPartHasChanged) {
    Place(SaveBlock("block", 10));
    PickFile(folder.filePath(QStringLiteral("frame.SPARK")));
    Run("file.save_as");
    const auto leaveAndComeBack = [this]() {
        Run("file.new");
        for (auto* tab : workspace.findChildren<QToolButton*>(QStringLiteral("otherDocumentTab"))) {
            if (tab->text().startsWith(QLatin1String("frame"))) {
                tab->click();
                return;
            }
        }
        ADD_FAILURE() << "no tab for the assembly";
    };
    leaveAndComeBack();
    ASSERT_EQ(session.ListBodies().size(), 1U);
    EXPECT_TRUE(Error().empty()) << Error();

    QTest::qWait(20); // For another time stamp
    SaveBlock("block", 25);
    leaveAndComeBack();
    EXPECT_NE(Error().find("block"), std::string::npos) << Error();
    EXPECT_NE(Error().find("Local Update"), std::string::npos) << Error();
    EXPECT_NEAR(Volume(LastBody()), 40.0 * 30.0 * 10.0, 1e-6) << "nothing changes without being asked";
    Click(QStringLiteral("updateComponentsButton"));
    EXPECT_NEAR(Volume(LastBody()), 40.0 * 30.0 * 25.0, 1e-6);
    EXPECT_TRUE(Error().empty()) << Error();
    leaveAndComeBack();
    EXPECT_TRUE(Error().empty()) << Error();
}

TEST_F(DesktopComponentTest, UpdatePartsTakesChangesThatAreNotSaved) {
    const QString block = SaveBlock("block", 10);
    Place(block);
    PickFile(folder.filePath(QStringLiteral("frame.SPARK")));
    Run("file.save_as");
    ASSERT_TRUE(workspace.OpenInTab(block));
    AddBox(5, 5, 5, {100, 0, 0}); // Not saved
    ASSERT_TRUE(workspace.OpenInTab(folder.filePath(QStringLiteral("frame.SPARK"))));
    const double before = Volume(LastBody());
    Click(QStringLiteral("updateComponentsButton"));
    EXPECT_NEAR(Volume(LastBody()), before + 125.0, 1e-6) << status;
}

TEST_F(DesktopComponentTest, OpeningNamesTheMissingParts) {
    const QString block = SaveBlock("block", 10);
    const QString assembly = folder.filePath(QStringLiteral("assembly.SPARK"));
    Place(block);
    PickFile(assembly);
    Run("file.save_as");
    EXPECT_NE(Row("assembly"), nullptr) << "the browser shows the new name";
    ASSERT_TRUE(QFile::remove(block));
    ASSERT_TRUE(workspace.OpenFile(assembly));
    EXPECT_NE(Error().find("missing, so it shows the copies that it keeps: block"), std::string::npos) << Error();
    ASSERT_EQ(session.ListFeatures().size(), 1u);
    EXPECT_NEAR(Volume(LastBody()), 40.0 * 30.0 * 10.0, 1e-6);

    // The assembly cannot be placed in itself.
    Place(SaveBlock("block", 10));
    Run("file.save");
    PickFile(assembly);
    Click(QStringLiteral("placeButton"));
    EXPECT_NE(Error().find("cannot be placed in itself"), std::string::npos) << Error();
}

TEST_F(DesktopComponentTest, PartsAreHeldTogetherAtPickedFaces) {
    const QString block = SaveBlock("block", 10);
    Place(block);
    Place(block, {{"y", 100}});
    const auto pick = [this](QDialog& panel, const char* field, const std::string& item) {
        panel.findChild<QToolButton*>(QString::fromLatin1(field))->click();
        Select(item);
    };
    ClickAndUse(QStringLiteral("constrainButton"), [&](QDialog& panel) {
        pick(panel, "first", Face("body_1", up));
        pick(panel, "second", Face("body_2", {0, 0, -1}));
        EXPECT_TRUE(panel.findChild<QWidget*>(QStringLiteral("angle"))->isHidden());
        Accept(panel, {{"offset", 2}});
    });
    ExpectAdded(FeatureType::Constraint, 3);
    EXPECT_EQ(session.ListFeatures().back().name, "Mate1");
    EXPECT_NEAR(session.ListBodies()[1].bounds.min.z, 12.0, 1e-3);
    EXPECT_TRUE(Row("block:2")->toolTip(0).contains(QStringLiteral("3 of 6"))) << Row("block:2")->toolTip(0).toStdString();

    // What contradicts is refused in the panel, with the reason.
    ClickAndUse(QStringLiteral("jointButton"), [&](QDialog& panel) {
        pick(panel, "first", Face("body_1", up));
        pick(panel, "second", Face("body_2", {0, 0, -1}));
        Accept(panel, {{"type", 0}});
    });
    EXPECT_NE(Error().find("does not fit"), std::string::npos) << Error();
    EXPECT_EQ(session.ListFeatures().size(), 3u);
}

TEST_F(DesktopComponentTest, PlusKeepsTheTypeOfAConstraint) {
    const QString block = SaveBlock("block", 10);
    Place(block);
    Place(block, {{"y", 100}});
    bool sawNext = false;
    WhenPanelOpens([&](QDialog& panel) {
        panel.findChild<QToolButton*>(QStringLiteral("first"))->click();
        Select(Face("body_1", up));
        panel.findChild<QToolButton*>(QStringLiteral("second"))->click();
        Select(Face("body_2", up));
        auto* type = panel.findChild<QComboBox*>(QStringLiteral("type"));
        type->setCurrentIndex(type->findText(QStringLiteral("Flush"), Qt::MatchStartsWith));
        panel.findChild<QDoubleSpinBox*>(QStringLiteral("offset"))->setValue(4.0);
        WhenPanelOpens([&](QDialog& next) {
            sawNext = true;
            EXPECT_TRUE(next.findChild<QComboBox*>(QStringLiteral("type"))->currentText().startsWith(QStringLiteral("Flush")));
            EXPECT_NEAR(next.findChild<QDoubleSpinBox*>(QStringLiteral("offset"))->value(), 0.0, 1.0e-9);
            next.reject();
        });
        panel.findChild<QPushButton*>(QStringLiteral("repeatButton"))->click();
    });
    Click(QStringLiteral("constrainButton"));
    EXPECT_TRUE(QTest::qWaitFor([&]() { return sawNext; }, 6000)) << status;
    EXPECT_EQ(session.ListFeatures().size(), 3u) << Error();
}

TEST_F(DesktopComponentTest, TheFirstConstraintSaysThatNothingIsGrounded) {
    const QString block = SaveBlock("block", 10);
    Place(block);
    Place(block, {{"y", 100}});
    const auto hold = [&](const spark3d::kernel::Vec3& side) {
        ClickAndUse(QStringLiteral("constrainButton"), [&](QDialog& panel) {
            panel.findChild<QToolButton*>(QStringLiteral("first"))->click();
            Select(Face("body_1", side));
            panel.findChild<QToolButton*>(QStringLiteral("second"))->click();
            Select(Face("body_2", side));
            Accept(panel, {{"type", 1}});
        });
    };
    // With the mouse, the first part is placed without being grounded.
    ASSERT_TRUE(session.SetParameter(session.ListFeatures()[0].id, "grounded", 0.0).ok);
    hold(up);
    ASSERT_EQ(session.ListFeatures().size(), 3u) << Error();
    EXPECT_NE(status.find("No part is grounded yet"), std::string::npos) << status;
    hold({1, 0, 0});
    ASSERT_EQ(session.ListFeatures().size(), 4u) << Error();
    EXPECT_EQ(status.find("No part is grounded yet"), std::string::npos) << "only once";
    ASSERT_TRUE(session.Undo().ok);
    ASSERT_TRUE(session.Undo().ok);
    ASSERT_TRUE(session.SetParameter(session.ListFeatures()[0].id, "grounded", 1.0).ok);
    hold(up);
    EXPECT_EQ(status.find("No part is grounded yet"), std::string::npos) << status;
}

TEST_F(DesktopComponentTest, MotionLinksTheJoints) {
    Click(QStringLiteral("motionButton"));
    EXPECT_NE(Error().find("Place parts"), std::string::npos) << Error();
    const QString block = SaveBlock("block", 10);
    Place(block);
    Place(block, {{"x", 40}});
    Place(block, {{"x", 80}});
    const auto pick = [this](QDialog& panel, const char* field, const std::string& item) {
        panel.findChild<QToolButton*>(QString::fromLatin1(field))->click();
        Select(item);
    };
    for (const auto& [body, offset] : std::map<std::string, double>{{"body_2", 5.0}, {"body_3", 30.0}}) {
        ClickAndUse(QStringLiteral("jointButton"), [&](QDialog& panel) {
            pick(panel, "first", Face("body_1", up));
            pick(panel, "second", Face(body, {0, 0, -1}));
            Accept(panel, {{"type", 1}, {"offset", offset}});
        });
        EXPECT_EQ(Error(), "");
    }
    ClickAndUse(QStringLiteral("motionButton"), [&](QDialog& panel) {
        EXPECT_EQ(panel.findChild<QComboBox*>(QStringLiteral("secondJoint"))->currentText(), QStringLiteral("Rotational Joint2"));
        EXPECT_TRUE(panel.findChild<QWidget*>(QStringLiteral("pitch"))->isHidden());
        EXPECT_TRUE(panel.findChild<QWidget*>(QStringLiteral("outline"))->isHidden());
        Accept(panel, {{"firstCount", 12}, {"secondCount", 36}});
    });
    ExpectAdded(FeatureType::Constraint, 6);
    const auto gears = session.ListFeatures().back();
    EXPECT_EQ(gears.name, "Gears1");
    EXPECT_EQ(gears.referenceFeatureIds.size(), 2u);
    ClickAndUse(QStringLiteral("motionButton"), [&](QDialog& panel) {
        Accept(panel, {{"type", 2}});
    });
    EXPECT_NE(Error(), "") << "there is no cylindrical joint for a screw";

    // A round pin follows the outline of a part.
    ClickAndUse(QStringLiteral("motionButton"), [&](QDialog& panel) {
        panel.findChild<QComboBox*>(QStringLiteral("type"))->setCurrentIndex(3);
        EXPECT_FALSE(panel.findChild<QWidget*>(QStringLiteral("outline"))->isHidden());
        EXPECT_TRUE(panel.findChild<QWidget*>(QStringLiteral("firstJoint"))->isHidden());
        panel.reject();
    });
    EXPECT_EQ(session.ListFeatures().size(), 6u);
}

TEST_F(DesktopComponentTest, PatternsKeepPlacedPartsApart) {
    Place(SaveBlock("block", 10));
    ClickAndUse(QStringLiteral("assemblyPatternButton"), [&](QDialog& panel) {
        Accept(panel, {{"countX", 3}, {"spacingX", 60}, {"countY", 1}});
    });
    ExpectAdded(FeatureType::PatternRectangular, 2);
    ASSERT_EQ(session.ListBodies().size(), 3u);
    EXPECT_NEAR(session.ListBodies()[2].bounds.min.x, 120.0, 1e-3);
    EXPECT_NE(Row("block:1, copy 2 in Rectangular Pattern1"), nullptr);
    // Other programs get the names of the parts.
    const auto file = spark3d::ui::desktop::AssemblyOf(session, "machine");
    ASSERT_EQ(file.roots.size(), 3u);
    EXPECT_EQ(file.roots[1].name, "block:2");
    EXPECT_EQ(file.roots[2].name, "block:3");
}

TEST_F(DesktopComponentTest, AnotherPartIsPutInTheSamePlace) {
    const QString block = SaveBlock("block", 10);
    const QString tall = SaveBlock("tall", 50);
    Place(block);
    Click(QStringLiteral("replaceComponentButton"));
    EXPECT_NE(Error().find("Select a placed part"), std::string::npos) << Error();
    Select("body_1");
    PickFile(tall);
    Click(QStringLiteral("replaceComponentButton"));
    EXPECT_EQ(session.ListFeatures()[0].name, "tall:1");
    EXPECT_NEAR(session.ListBodies()[0].bounds.max.z, 50.0, 1e-3);
}

TEST_F(DesktopComponentTest, APartIsOpenedFromItsAssemblyAndBack) {
    const QString block = SaveBlock("block", 10);
    const QString assembly = folder.filePath(QStringLiteral("assembly.SPARK"));
    Place(block);
    Place(block, {{"y", 100}});
    PickFile(assembly);
    Run("file.save_as");

    Select("body_2");
    Click(QStringLiteral("openPartButton"));
    ASSERT_EQ(session.ListFeatures().size(), 1u) << Error();
    ASSERT_TRUE(session.SetParameter(session.ListFeatures()[0].id, "dz", 25).ok);
    Run("file.save");
    Click(QStringLiteral("returnToAssemblyButton"));
    ASSERT_EQ(session.ListBodies().size(), 2u) << Error();
    EXPECT_NEAR(session.ListBodies()[0].bounds.max.z, 25.0, 1e-3);
    EXPECT_NEAR(session.ListBodies()[1].bounds.max.z, 25.0, 1e-3);

    Click(QStringLiteral("returnToAssemblyButton"));
    EXPECT_NE(Error().find("was not opened from"), std::string::npos) << Error();
}

TEST_F(DesktopComponentTest, AGlueJointShowsItsArea) {
    const auto lower = AddBox(60, 40, 10);
    const auto upper = AddBox(60, 40, 10, {30, 0, 10});
    Select(Face(lower, up));
    ClickAndUse("glueJointButton", [&](QDialog& panel) {
        QCoreApplication::processEvents();
        // The window is not shown, so ask for the height that the inputs would like.
        auto* inputs = panel.findChild<QScrollArea*>("panelScroll")->widget()->layout();
        const int before = inputs->totalHeightForWidth(panel.width());
        panel.findChild<QToolButton*>("otherBody")->click();
        Select(upper);
        panel.findChild<QLineEdit*>("text")->setText("Epoxy");
        panel.findChild<QDoubleSpinBox*>("shearStrength")->setValue(20);
        const auto* label = panel.findChild<QLabel*>("facts");
        const auto facts = label->text();
        EXPECT_TRUE(facts.contains(spark3d::viewport::AreaText(1200.0, spark3d::document::LengthUnit::Millimeter))) << facts.toStdString();
        EXPECT_TRUE(facts.contains("24000")) << facts.toStdString();
        QCoreApplication::processEvents();
        // By at least one line. The number of lines depends on the font.
        EXPECT_GE(inputs->totalHeightForWidth(panel.width()), before + label->fontMetrics().lineSpacing()) << "the panel grows with the text";
        Accept(panel, {});
    });
    ExpectAdded(FeatureType::GlueJoint, 3);
    const auto joint = session.ListFeatures().back();
    EXPECT_EQ(joint.text, "Epoxy");
    EXPECT_EQ(joint.toolBodyId, upper);
}

TEST_F(DesktopComponentTest, PairsThatAreTooCloseAreListedAndAccepted) {
    const QString block = SaveBlock("block", 10); // 10 mm high
    Place(block);
    Place(block, {{"x", 0}, {"z", 9}});
    Place(block, {{"x", 0}, {"z", 19.2}});
    ClickAndUse(QStringLiteral("interferenceButton"), [&](QDialog& panel) {
        auto* table = panel.findChild<QTreeWidget*>(QStringLiteral("clearanceTable"));
        ASSERT_EQ(table->topLevelItemCount(), 1);
        EXPECT_TRUE(table->topLevelItem(0)->text(2).startsWith(QStringLiteral("Overlap of")));
        panel.findChild<QDoubleSpinBox*>(QStringLiteral("least"))->setValue(0.5);
        panel.findChild<QPushButton*>(QStringLiteral("clearanceCheck"))->click();
        ASSERT_EQ(table->topLevelItemCount(), 2);
        EXPECT_TRUE(table->topLevelItem(1)->text(2).startsWith(QStringLiteral("Gap of 0.2")));
        table->setCurrentItem(table->topLevelItem(0));
        panel.findChild<QPushButton*>(QStringLiteral("clearanceIgnore"))->click();
        EXPECT_EQ(table->topLevelItemCount(), 1);
        Accept(panel);
    });
    const auto settings = spark3d::document::ReadClearanceSettings(session);
    EXPECT_NEAR(settings.least, 0.5, 1e-9);
    EXPECT_EQ(settings.ignored.size(), 1U);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_TRUE(spark3d::document::ReadClearanceSettings(session).ignored.empty());
}

TEST_F(DesktopComponentTest, InterferenceChecksPartsAsTheirFilesAreNow) {
    const QString block = SaveBlock("block", 10);
    Place(block);
    Place(block, {{"x", 0}, {"z", 9}});
    SaveBlock("block", 8); // Now there is a gap of 1.
    ClickAndUse(QStringLiteral("interferenceButton"), [&](QDialog& panel) {
        EXPECT_EQ(panel.findChild<QTreeWidget*>(QStringLiteral("clearanceTable"))->topLevelItemCount(), 0);
        const QString summary = panel.findChild<QLabel*>(QStringLiteral("clearanceSummary"))->text();
        EXPECT_TRUE(summary.contains(QStringLiteral("updated first"))) << summary.toStdString();
        panel.reject();
    });
    EXPECT_NEAR(session.ListBodies().at(0).volume, 40.0 * 30.0 * 8.0, 1.0e-6);
}

TEST_F(DesktopComponentTest, InterferenceSaysHowManyPartsItChecked) {
    const QString block = SaveBlock("block", 10);
    Place(block);
    Place(block, {{"x", 0}, {"z", 9}});
    Place(block, {{"x", 200}});
    ClickAndUse(QStringLiteral("interferenceButton"), [&](QDialog& panel) {
        const auto summary = [&]() { return panel.findChild<QLabel*>(QStringLiteral("clearanceSummary"))->text(); };
        auto* table = panel.findChild<QTreeWidget*>(QStringLiteral("clearanceTable"));
        auto* all = panel.findChild<QPushButton*>(QStringLiteral("clearanceCheckAll"));
        EXPECT_FALSE(summary().contains(QStringLiteral("Checked only")));
        EXPECT_FALSE(all->isEnabled());
        panel.findChild<QToolButton*>(QStringLiteral("parts"))->click();
        Select("body_3");
        panel.findChild<QPushButton*>(QStringLiteral("clearanceCheck"))->click();
        EXPECT_TRUE(summary().startsWith(QStringLiteral("Checked only 1 of 3 parts."))) << summary().toStdString();
        EXPECT_EQ(table->topLevelItemCount(), 0);
        ASSERT_TRUE(all->isEnabled());
        all->click();
        EXPECT_FALSE(summary().contains(QStringLiteral("Checked only")));
        EXPECT_EQ(table->topLevelItemCount(), 1);
        panel.reject();
    });
}

TEST_F(DesktopComponentTest, APartFindsItsWayOut) {
    const QString block = SaveBlock("block", 10);
    Place(block);
    Place(block, {{"x", 0}, {"z", 10}});
    ClickAndUse(QStringLiteral("removalPathButton"), [&](QDialog& panel) {
        auto* note = panel.findChild<QLabel*>(QStringLiteral("removalNote"));
        panel.findChild<QPushButton*>(QStringLiteral("removalFind"))->click();
        EXPECT_EQ(note->text(), QStringLiteral("Select what comes out."));
        panel.findChild<QToolButton*>(QStringLiteral("parts"))->click();
        Select("body_2");
        panel.findChild<QPushButton*>(QStringLiteral("removalFind"))->click();
        EXPECT_TRUE(note->text().startsWith(QStringLiteral("Comes out in 1 step"))) << note->text().toStdString();
        EXPECT_TRUE(panel.findChild<QToolButton*>(QStringLiteral("removalPlay"))->isEnabled());
        Accept(panel);
    });
}

TEST_F(DesktopComponentTest, SomePartsOfAnAssemblyAreLoadedLater) {
    Place(SaveBlock("block", 10));
    Place(SaveBlock("plate", 20), {{"y", 100}});
    const auto listed = [](QDialog& panel) { return panel.findChild<QListWidget*>(QStringLiteral("loadedParts")); };
    ClickAndUse(QStringLiteral("loadPartsButton"), [&](QDialog& panel) {
        ASSERT_EQ(listed(panel)->count(), 2);
        listed(panel)->item(1)->setCheckState(Qt::Unchecked);
        EXPECT_EQ(panel.findChild<QLabel*>(QStringLiteral("loadNote"))->text(), QStringLiteral("1 of 2 parts will be loaded."));
        Accept(panel);
    });
    EXPECT_EQ(session.ListBodies().size(), 1U);
    const QString file = folder.filePath(QStringLiteral("large.SPARK"));
    ASSERT_TRUE(spark3d::document::SaveDocument(session.ExportState(), file.toStdString()));

    // It opens with the same choice as before.
    QTimer::singleShot(0, [&]() {
        auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
        ASSERT_NE(dialog, nullptr);
        NameFile(*dialog, file);
        WhenPanelOpens([&](QDialog& panel) {
            EXPECT_EQ(listed(panel)->item(0)->checkState(), Qt::Checked);
            EXPECT_EQ(listed(panel)->item(1)->checkState(), Qt::Unchecked);
            panel.findChild<QPushButton*>(QStringLiteral("loadNone"))->click();
            listed(panel)->item(1)->setCheckState(Qt::Checked);
            Accept(panel);
        });
        static_cast<QDialog*>(dialog)->accept();
    });
    workspace.findChild<QAction*>(QStringLiteral("openPartlyAction"))->trigger();
    ASSERT_EQ(session.ListBodies().size(), 1U);
    EXPECT_FALSE(session.ListFeatures()[1].notLoaded);
    EXPECT_TRUE(session.ListFeatures()[0].notLoaded);
    EXPECT_EQ(Error(), "");
}

TEST_F(DesktopComponentTest, APointCloudIsAttachedAndHidden) {
    const QString file = folder.filePath(QStringLiteral("scan.xyz"));
    {
        QFile out(file);
        ASSERT_TRUE(out.open(QIODevice::WriteOnly));
        out.write("0 0 0 255 0 0\n1 0 0 0 255 0\n1 2 0.5 0 0 255\n");
    }
    QTimer::singleShot(0, [&]() {
        auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
        ASSERT_NE(dialog, nullptr);
        NameFile(*dialog, file);
        WhenPanelOpens([&](QDialog& panel) {
            const auto* note = panel.findChild<QLabel*>(QStringLiteral("cloudNote"));
            EXPECT_TRUE(note->text().startsWith(QStringLiteral("3 points."))) << note->text().toStdString();
            EXPECT_TRUE(note->text().contains(QStringLiteral("500 mm"))) << note->text().toStdString();
            Accept(panel, {{"units", 1}, {"x", 10}});
        });
        static_cast<QDialog*>(dialog)->accept();
    });
    Click(QStringLiteral("pointCloudButton"));
    auto clouds = spark3d::document::ReadPointClouds(session);
    ASSERT_EQ(clouds.size(), 1U) << Error();
    EXPECT_EQ(clouds[0].unit, 1.0);
    EXPECT_NEAR(clouds[0].place.origin.x, 10.0, 1e-9);
    ASSERT_NE(Row("scan"), nullptr);

    // The document names the file from its own folder, whatever that is called.
    const QString saved = folder.filePath(QStringLiteral("site.SPARK"));
    ASSERT_TRUE(spark3d::document::SaveDocument(session.ExportState(), saved.toStdString()));
    const auto text = spark3d::document::ReadDocumentText(saved.toStdString());
    ASSERT_TRUE(text);
    EXPECT_EQ(text.value.find(folder.path().toStdString()), std::string::npos);
    ASSERT_TRUE(QFile::remove(file));
    ASSERT_TRUE(workspace.OpenFile(saved)) << Error();
    clouds = spark3d::document::ReadPointClouds(session);
    ASSERT_EQ(clouds.size(), 1U);
    EXPECT_EQ(clouds[0].file, spark3d::document::ComponentFileName(file.toStdString()));
}

TEST_F(DesktopComponentTest, TheBillOfMaterialsIsShownAndExported) {
    const QString block = SaveBlock("block", 10);
    Place(block);
    Place(block, {{"y", 100}});
    ClickAndUse(QStringLiteral("mirrorButton"), [&](QDialog& panel) {
        panel.findChild<QToolButton*>(QStringLiteral("targetBody"))->click();
        Select("body_1");
        Accept(panel);
    });
    const QString csv = folder.filePath(QStringLiteral("parts.csv"));
    ClickAndUse(QStringLiteral("bomButton"), [&](QDialog& dialog) {
        auto* table = dialog.findChild<QTreeWidget*>(QStringLiteral("bomTable"));
        ASSERT_NE(table, nullptr);
        ASSERT_EQ(table->topLevelItemCount(), 1); // The mirror image of a block is a block.
        EXPECT_EQ(table->topLevelItem(0)->text(1), QStringLiteral("3"));
        table->topLevelItem(0)->setText(9, QStringLiteral("=1+1")); // A spreadsheet must not run it.
        QCoreApplication::processEvents();
        PickFile(csv);
        dialog.findChild<QPushButton*>(QStringLiteral("bomExport"))->click();
        dialog.reject();
    });
    QFile file(csv);
    ASSERT_TRUE(file.open(QIODevice::ReadOnly));
    const QByteArray text = file.readAll();
    EXPECT_TRUE(text.contains("\"1\",\"3\",\"block\",\"block\"")) << text.toStdString();
    EXPECT_TRUE(text.contains(",\"'=1+1\"")) << text.toStdString();
}

TEST_F(DesktopComponentTest, TheBillOfMaterialsCanBeChanged) {
    Place(SaveBlock("block", 10));
    Place(SaveBlock("plate", 20), {{"y", 100}});
    ClickAndUse(QStringLiteral("bomButton"), [&](QDialog& dialog) {
        auto* table = dialog.findChild<QTreeWidget*>(QStringLiteral("bomTable"));
        ASSERT_EQ(table->topLevelItemCount(), 2);
        const auto type = [&](int row, int column, const QString& text) {
            table->topLevelItem(row)->setText(column, text);
            QCoreApplication::processEvents();
        };
        type(1, 0, QStringLiteral("1")); // The plate comes first, and the block takes the next free number.
        EXPECT_EQ(table->topLevelItem(0)->text(3), QStringLiteral("plate"));
        EXPECT_EQ(table->topLevelItem(1)->text(0), QStringLiteral("2"));
        type(0, 9, QStringLiteral("Base"));
        type(0, 2, QStringLiteral("P-100"));
        EXPECT_EQ(table->topLevelItem(0)->text(9), QStringLiteral("Base"));
        type(1, 8, QStringLiteral("Reference"));
        EXPECT_EQ(table->topLevelItemCount(), 1);
        EXPECT_TRUE(dialog.findChild<QLabel*>(QStringLiteral("bomTotal"))->text().contains(table->topLevelItem(0)->text(7)));
        dialog.findChild<QComboBox*>(QStringLiteral("bomView"))->setCurrentIndex(2);
        EXPECT_EQ(table->topLevelItemCount(), 2); // Where the reference can be taken back
        dialog.reject();
    });
    const auto settings = spark3d::document::ReadBomSettings(session);
    EXPECT_EQ(settings.parts.size(), 2U);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_EQ(spark3d::document::ReadBomSettings(session).parts.size(), 1U);
}

TEST_F(DesktopComponentTest, DesignViewsKeepWhatIsHidden) {
    Place(SaveBlock("block", 10));
    Place(SaveBlock("plate", 20), {{"y", 100}});
    const auto rowOf = [&](const QString& text) {
        const auto found = workspace.findChild<QTreeWidget*>(QStringLiteral("modelBrowser"))->findItems(text, Qt::MatchExactly | Qt::MatchRecursive);
        return found.isEmpty() ? nullptr : found.front();
    };
    const auto activate = [&](const QString& text) {
        auto* row = rowOf(text);
        ASSERT_NE(row, nullptr) << text.toStdString();
        emit row->treeWidget()->itemDoubleClicked(row, 0);
        QCoreApplication::processEvents();
    };
    workspace.ExecuteRegistryCommand(QStringLiteral("asm.new_view"));
    ASSERT_NE(rowOf(QStringLiteral("View: View1")), nullptr);
    Select("body_1");
    workspace.ExecuteRegistryCommand(QStringLiteral("view.hide"));
    EXPECT_EQ(workspace.HiddenBodies().size(), 1U);
    activate(QStringLiteral("Default"));
    EXPECT_TRUE(workspace.HiddenBodies().empty());
    activate(QStringLiteral("View1"));
    EXPECT_EQ(workspace.HiddenBodies().count("body_1"), 1U);
    ASSERT_TRUE(session.Undo().ok); // Back to the default view
    ASSERT_TRUE(session.Undo().ok);
    workspace.RefreshFromDocument();
    EXPECT_EQ(workspace.HiddenBodies().size(), 1U);

    workspace.ExecuteRegistryCommand(QStringLiteral("asm.new_position"));
    EXPECT_NE(rowOf(QStringLiteral("Position: Position1")), nullptr);
    activate(QStringLiteral("Main"));
    EXPECT_NE(rowOf(QStringLiteral("Position: Main")), nullptr);
}

TEST_F(DesktopComponentTest, APartFollowsThePatternOfTheClickedPart) {
    const QString strip = folder.filePath(QStringLiteral("strip.SPARK"));
    {
        DocumentSession part;
        FeatureNode f;
        f.type = FeatureType::Box;
        f.parameters = {{"dx", 60}, {"dy", 60}, {"dz", 5}};
        const auto body = part.AddFeature(f).affectedBodyIds.at(0);
        FeatureNode hole;
        hole.type = FeatureType::Hole;
        hole.targetBodyId = body;
        for (const auto& face : part.ListFaces(body)) {
            hole.targetFaceId = face.info.normal.z > 0.99 ? face.id : hole.targetFaceId;
        }
        hole.parameters = {{"diameter", 4}, {"throughAll", 1}};
        const auto drilled = part.AddFeature(hole);
        ASSERT_TRUE(drilled.ok) << drilled.error;
        FeatureNode row;
        row.type = FeatureType::PatternRectangular;
        row.name = "Row";
        row.targetBodyId = body;
        row.referenceFeatureIds = {drilled.affectedFeatureIds.at(0)};
        row.parameters = {{"countX", 2}, {"countY", 1}, {"spacingX", 20}};
        const auto repeated = part.AddFeature(row);
        ASSERT_TRUE(repeated.ok) << repeated.error;
        ASSERT_TRUE(spark3d::document::SaveDocument(part.ExportState(), strip.toStdString()).ok);
    }
    Place(SaveBlock("block", 10));
    Place(strip, {{"y", 100}});
    Place(strip, {{"y", 200}});
    const auto bodies = session.ListBodies();
    ASSERT_EQ(bodies.size(), 3U);
    ClickAndUse(QStringLiteral("patternFollowButton"), [&](QDialog& panel) {
        Select(bodies[0].id);
        EXPECT_TRUE(panel.findChild<QToolButton*>(QStringLiteral("targetBody"))->isChecked()) << "more parts can follow";
        panel.findChild<QToolButton*>(QStringLiteral("patternPart"))->click();
        Select(bodies[2].id);
        EXPECT_EQ(panel.findChild<QComboBox*>(QStringLiteral("pattern"))->currentIndex(), 1);
        Accept(panel);
    });
    const auto made = session.ListFeatures().back();
    ASSERT_EQ(made.type, FeatureType::PatternFollow) << Error();
    EXPECT_EQ(made.targetBodyId, bodies[0].id);
    EXPECT_EQ(made.toolBodyId, bodies[2].id);
    EXPECT_EQ(session.ListBodies().size(), 4U);
    ASSERT_TRUE(session.Undo().ok);

    // All parts that were selected before get copies, in one step for Undo.
    const auto before = session.ListFeatures().size();
    Select(bodies[0].id);
    Select(bodies[1].id, true);
    ClickAndUse(QStringLiteral("patternFollowButton"), [&](QDialog& panel) {
        EXPECT_TRUE(panel.findChild<QToolButton*>(QStringLiteral("targetBody"))->isChecked());
        panel.findChild<QToolButton*>(QStringLiteral("patternPart"))->click();
        Select(bodies[2].id);
        Accept(panel);
    });
    const auto features = session.ListFeatures();
    ASSERT_EQ(features.size(), before + 2) << Error();
    EXPECT_EQ(features[before].targetBodyId, bodies[0].id);
    EXPECT_EQ(features[before + 1].targetBodyId, bodies[1].id);
    EXPECT_NE(features[before].name, features[before + 1].name);
    EXPECT_EQ(session.ListBodies().size(), 5U);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_EQ(session.ListFeatures().size(), before);
}

TEST_F(DesktopComponentTest, SimplifySavesALightPart) {
    Place(SaveBlock("block", 10));
    Place(SaveBlock("plate", 40), {{"y", 100}});
    const QString file = folder.filePath(QStringLiteral("light.SPARK"));
    ClickAndUse(QStringLiteral("simplifyButton"), [&](QDialog& panel) {
        panel.findChild<QDoubleSpinBox*>(QStringLiteral("smallest"))->setValue(20.0);
        PickFile(file);
        Accept(panel);
    });
    EXPECT_EQ(session.ListBodies().size(), 1U);
    EXPECT_TRUE(QFile::exists(file));
}

TEST_F(DesktopComponentTest, PartsWeighWhatTheMaterialInTheirFileWeighs) {
    const QString block = SaveBlock("block", 10);
    auto state = spark3d::document::LoadDocument(block.toStdString());
    ASSERT_TRUE(state) << state.error;
    state.value.properties["material"] = "Tungsten Mix"; // Only this file describes it.
    state.value.properties["materialData"] = "name,density\nTungsten Mix,17000\n";
    ASSERT_TRUE(spark3d::document::SaveDocument(state.value, block.toStdString()));
    Place(block);
    ClickAndUse(QStringLiteral("bomButton"), [&](QDialog& dialog) {
        const auto* line = dialog.findChild<QTreeWidget*>(QStringLiteral("bomTable"))->topLevelItem(0);
        ASSERT_NE(line, nullptr);
        EXPECT_EQ(line->text(4), QStringLiteral("Tungsten Mix"));
        EXPECT_NEAR(line->text(6).toDouble(), line->text(5).toDouble() * 17000.0e-9, 1.0e-4);
        dialog.reject();
    });
}

TEST_F(DesktopComponentTest, TheMouseDragsPartsWithinTheirJoints) {
    const QString block = SaveBlock("block", 10);
    Place(block);
    Place(block, {{"x", 60}});
    auto* view = new spark3d::viewport::ViewportWidget;
    workspace.AttachViewport(view);
    workspace.resize(1200, 800);
    workspace.show();
    ASSERT_TRUE(QTest::qWaitForWindowExposed(&workspace));
    QObject::connect(&workspace, &DesktopWorkspace::DocumentMutated, view, [&]() { view->SyncDocument(session); });
    view->SyncDocument(session);
    view->SetStandardView(spark3d::viewport::StandardView::Top);
    QTest::qWait(50);

    const auto find = [&](const std::string& body) {
        for (int y = 5; y < view->height(); y += 10) {
            for (int x = 5; x < view->width(); x += 10) {
                if (view->ItemAt(x, y, spark3d::viewport::SelectionFilter::Bodies).bodyId == body) {
                    return QPoint(x + 5, y + 5);
                }
            }
        }
        ADD_FAILURE() << body << " is not in view";
        return QPoint();
    };
    const auto drag = [&](const std::string& body, QPoint by) {
        const QPoint from = find(body);
        QTest::mousePress(view, Qt::LeftButton, {}, from);
        for (int i = 1; i <= 4; ++i) {
            const QPointF at = from + by * i / 4;
            QMouseEvent move(QEvent::MouseMove, at, view->mapToGlobal(at), Qt::NoButton, Qt::LeftButton, {});
            QApplication::sendEvent(view, &move);
        }
        QTest::mouseRelease(view, Qt::LeftButton, {}, from + by);
    };
    const auto camera = view->CaptureCameraState();
    const auto steps = session.ContentId();
    drag("body_1", {0, 40});
    EXPECT_EQ(session.ContentId(), steps);
    EXPECT_NE(status.find("grounded"), std::string::npos) << status;
    const auto before = session.ListBodies()[1].bounds.min;
    drag("body_2", {0, -40});
    const auto after = session.ListBodies()[1].bounds.min;
    EXPECT_NEAR(after.x, before.x, 1e-3);
    EXPECT_GT(after.y, before.y + 1.0);
    EXPECT_NEAR(after.z, before.z, 1e-3);
    EXPECT_EQ(view->CaptureCameraState().position, camera.position); // The view stays.
    Run("edit.undo"); // The whole drag is one step.
    EXPECT_NEAR(session.ListBodies()[1].bounds.min.y, before.y, 1e-9);

    FeatureNode contact;
    contact.type = FeatureType::Constraint;
    contact.toolBodyIds = {"body_1", "body_2"};
    contact.parameters = {{"kind", static_cast<double>(spark3d::document::ConstraintKind::ContactSet)}};
    ASSERT_TRUE(session.AddFeature(contact).ok);
    workspace.RefreshFromDocument();
    drag("body_2", {-600, 0});
    EXPECT_NEAR(session.ListBodies()[1].bounds.min.x, 40.0, 0.06) << status;
    workspace.AttachViewport(nullptr);
    delete view;
}

TEST_F(DesktopComponentTest, PartsAreJoinedWhereTheyAre) {
    Click(QStringLiteral("rigidGroupButton"));
    EXPECT_NE(Error().find("Place at least 2"), std::string::npos) << Error();
    const QString block = SaveBlock("block", 10);
    Place(block);
    Place(block, {{"x", 60}, {"z", 7}});
    Place(block, {{"y", 90}});
    const auto pick = [this](QDialog& panel, const char* field, const std::string& item) {
        panel.findChild<QToolButton*>(QString::fromLatin1(field))->click();
        Select(item);
    };
    ClickAndUse(QStringLiteral("asBuiltJointButton"), [&](QDialog& panel) {
        EXPECT_EQ(panel.findChild<QWidget*>(QStringLiteral("firstOrigin")), nullptr);
        pick(panel, "first", Face("body_1", up));
        pick(panel, "second", "body_2");
        EXPECT_TRUE(panel.findChild<QWidget*>(QStringLiteral("offset"))->isHidden());
        EXPECT_TRUE(panel.findChild<QWidget*>(QStringLiteral("flipped"))->isHidden());
        Accept(panel);
    });
    ExpectAdded(FeatureType::Constraint, 4);
    EXPECT_EQ(session.ListFeatures().back().name, "Rotational Joint1");
    EXPECT_NEAR(session.ListBodies()[1].bounds.min.x, 60.0, 1e-6);
    EXPECT_NEAR(session.ListBodies()[1].bounds.min.z, 7.0, 1e-6);
    EXPECT_TRUE(Row("block:2")->toolTip(0).contains(QStringLiteral("1 of 6"))) << Row("block:2")->toolTip(0).toStdString();

    Select("body_2");
    Select("body_3", true);
    ClickAndAccept(QStringLiteral("rigidGroupButton"));
    ExpectAdded(FeatureType::Constraint, 5);
    EXPECT_EQ(session.ListFeatures().back().name, "Rigid Group1");
    EXPECT_EQ(session.ListFeatures().back().toolBodyIds.size(), 2u);
    ClickAndAccept(QStringLiteral("contactSetButton"));
    EXPECT_EQ(session.ListFeatures().back().name, "Contact Set1") << Error();
}

TEST_F(DesktopComponentTest, AJointHoldsOnToAJointOrigin) {
    const QString block = SaveBlock("block", 10);
    Place(block);
    Place(block, {{"y", 100}});
    const auto pick = [this](QDialog& panel, const char* field, const std::string& item) {
        panel.findChild<QToolButton*>(QString::fromLatin1(field))->click();
        Select(item);
    };
    ClickAndUse(QStringLiteral("jointOriginButton"), [&](QDialog& panel) {
        pick(panel, "place", Face("body_1", up));
        Accept(panel, {{"z", 15}});
    });
    ExpectAdded(FeatureType::JointOrigin, 3);
    EXPECT_NEAR(session.ListFeatures().back().plane.origin.z, 25.0, 1e-6);
    ClickAndUse(QStringLiteral("jointButton"), [&](QDialog& panel) {
        auto* origin = panel.findChild<QComboBox*>(QStringLiteral("firstOrigin"));
        ASSERT_NE(origin, nullptr);
        EXPECT_EQ(origin->itemText(1).toStdString(), "Joint Origin1 on block:1");
        origin->setCurrentIndex(1);
        pick(panel, "second", Face("body_2", {0, 0, -1}));
        Accept(panel);
    });
    ExpectAdded(FeatureType::Constraint, 4);
    EXPECT_NEAR(session.ListBodies()[1].bounds.min.z, 25.0, 1e-5);
}

TEST_F(DesktopComponentTest, PartsAreCopiedWithTheirConstraints) {
    Click(QStringLiteral("copyWithJointsButton"));
    EXPECT_NE(Error().find("Select the parts"), std::string::npos) << Error();
    const QString block = SaveBlock("block", 10);
    Place(block);
    Place(block, {{"y", 100}});
    const auto pick = [this](QDialog& panel, const QString& field, const std::string& item) {
        panel.findChild<QToolButton*>(field)->click();
        Select(item);
    };
    ClickAndUse(QStringLiteral("constrainButton"), [&](QDialog& panel) {
        pick(panel, QStringLiteral("first"), Face("body_1", up));
        pick(panel, QStringLiteral("second"), Face("body_2", {0, 0, -1}));
        Accept(panel);
    });
    const auto mate = QString::fromStdString(session.ListFeatures().back().id);
    Select("body_2");
    ClickAndUse(QStringLiteral("copyWithJointsButton"), [&](QDialog& panel) {
        pick(panel, mate, Face("body_1", {0, 0, -1}));
        Accept(panel, {{"x", 5}});
    });
    ASSERT_EQ(session.ListFeatures().size(), 5u) << Error();
    EXPECT_EQ(session.ListFeatures()[3].name, "block:3");
    EXPECT_EQ(session.ListFeatures()[4].name, "Mate2");
    EXPECT_NEAR(session.ListBodies()[2].bounds.max.z, 0.0, 1e-5);
    Run("edit.undo");
    EXPECT_EQ(session.ListFeatures().size(), 3u);
}

TEST_F(DesktopComponentTest, TheExplodedViewIsDraggedAndSaved) {
    const QString block = SaveBlock("block", 10);
    Place(block);
    Place(block, {{"x", 0}, {"z", 10}});
    auto* view = new spark3d::viewport::ViewportWidget;
    workspace.AttachViewport(view);
    workspace.resize(1200, 800);
    workspace.show();
    ASSERT_TRUE(QTest::qWaitForWindowExposed(&workspace));
    QObject::connect(&workspace, &DesktopWorkspace::DocumentMutated, view, [&]() { view->SyncDocument(session); });
    view->SyncDocument(session);
    const auto content = session.ContentId();
    ClickAndUse(QStringLiteral("explodeButton"), [&](QDialog& panel) { Accept(panel, {{"spacing", 400}}); });
    view->SetStandardView(spark3d::viewport::StandardView::Front);
    QTest::qWait(50);

    // Going up from the lower block, there is a gap before the upper one.
    const auto bodyAt = [&](int y) {
        return view->ItemAt(view->width() / 2, y, spark3d::viewport::SelectionFilter::Bodies).bodyId;
    };
    const auto lowest = [&](const std::string& body) {
        for (int y = view->height() - 1; y > 0; --y) {
            if (bodyAt(y) == body) {
                return y;
            }
        }
        return -1;
    };
    const auto highest = [&](const std::string& body) {
        for (int y = 0; y < view->height(); ++y) {
            if (bodyAt(y) == body) {
                return y;
            }
        }
        return -1;
    };
    const int start = lowest("body_2");
    ASSERT_GT(start, 0);
    EXPECT_GT(highest("body_1"), start + 5);

    const QPoint from(view->width() / 2, start - 3);
    const QPoint to = from - QPoint(0, 40);
    QTest::mousePress(view, Qt::LeftButton, {}, from);
    QMouseEvent move(QEvent::MouseMove, QPointF(to), view->mapToGlobal(QPointF(to)), Qt::NoButton, Qt::LeftButton, {});
    QApplication::sendEvent(view, &move);
    QTest::mouseRelease(view, Qt::LeftButton, {}, to);
    EXPECT_NEAR(lowest("body_2"), start - 40, 2);
    EXPECT_EQ(session.ContentId(), content); // Only the view

    const QString file = folder.filePath(QStringLiteral("assembly.SPARK"));
    PickFile(file);
    Run("file.save_as");
    Click(QStringLiteral("presentationExplodeButton")); // The same view, from the other tab
    EXPECT_EQ(status, "The parts are together again.");
    const auto saved = spark3d::document::LoadDocument(file.toStdString());
    ASSERT_TRUE(saved) << saved.error;
    EXPECT_NE(saved.value.properties.at("explodedView").find("body_2"), std::string::npos);
    workspace.AttachViewport(nullptr);
    delete view;
}

TEST_F(DesktopComponentTest, IMatesConnectAPartWhenItIsPlaced) {
    const auto withMate = [this](const char* name, double height, Vec3 normal) {
        const QString path = SaveBlock(name, height);
        ASSERT_TRUE(workspace.OpenFile(path));
        const auto body = session.ListBodies().front().id;
        ClickAndUse(QStringLiteral("imateButton"), [&](QDialog& panel) {
            Select(Face(body, normal));
            EXPECT_EQ(panel.findChild<QLineEdit*>(QStringLiteral("mateName"))->text(), QStringLiteral("iMate1"));
            panel.findChild<QLineEdit*>(QStringLiteral("mateName"))->setText(QStringLiteral("Seat"));
            Accept(panel, {{"offset", 1.5}});
        });
        EXPECT_NE(session.Record("imates").find("Seat"), std::string::npos) << status;
        Run("file.save");
    };
    withMate("base", 10, up);
    withMate("top", 20, {0, 0, -1});
    // The panel changes and deletes those that are there.
    ClickAndUse(QStringLiteral("imateButton"), [&](QDialog& panel) {
        panel.findChild<QComboBox*>(QStringLiteral("which"))->setCurrentIndex(1);
        EXPECT_EQ(panel.findChild<QLineEdit*>(QStringLiteral("mateName"))->text(), QStringLiteral("Seat"));
        panel.findChild<QCheckBox*>(QStringLiteral("removed"))->setChecked(true);
        Accept(panel);
    });
    EXPECT_EQ(session.Record("imates"), "");
    ASSERT_TRUE(session.Undo().ok); // An assembly shows an open part as it is now, also when it is not saved.
    Run("file.new");
    Place(folder.filePath(QStringLiteral("base.SPARK")));
    ExpectAdded(FeatureType::Component, 1);
    Place(folder.filePath(QStringLiteral("top.SPARK")), {{"z", 80}});
    ASSERT_EQ(session.ListFeatures().size(), 3u) << status;
    EXPECT_EQ(session.ListFeatures().back().type, FeatureType::Constraint);
    EXPECT_EQ(status, "Connected by iMates: Seat.");
    EXPECT_NEAR(session.ListBodies()[1].bounds.min.z, 13.0, 1e-3);
    ASSERT_TRUE(session.RemoveFeature(session.ListFeatures().back().id).ok);
    Click(QStringLiteral("connectIMatesButton"));
    EXPECT_EQ(session.ListFeatures().size(), 3u) << status;
    Click(QStringLiteral("connectIMatesButton"));
    EXPECT_EQ(status, "No two parts have free iMates with the same name and type.");
}

TEST_F(DesktopComponentTest, APartAdaptsToTheOnesAroundIt) {
    DocumentSession bar;
    ASSERT_TRUE(bar.SetGlobalParameter("Length", "30").ok);
    FeatureNode f;
    f.type = FeatureType::Box;
    f.parameters = {{"dx", 30}, {"dy", 5}, {"dz", 5}};
    f.formulas = {{"dx", "Length"}};
    ASSERT_TRUE(bar.AddFeature(f).ok);
    const QString path = folder.filePath(QStringLiteral("bar.SPARK"));
    ASSERT_TRUE(spark3d::document::SaveDocument(bar.ExportState(), path.toStdString()).ok);
    const QString block = SaveBlock("block", 10);
    Place(block);
    Place(block, {{"x", 100}});
    Click(QStringLiteral("adaptSizeButton"));
    EXPECT_NE(Error().find("No part here has parameters"), std::string::npos) << Error();
    Place(path, {{"x", 40}});
    ClickAndUse(QStringLiteral("adaptSizeButton"), [&](QDialog& panel) {
        Select(Face("body_1", {1, 0, 0}));
        Select(Face("body_2", {-1, 0, 0}));
        EXPECT_NE(panel.findChild<QLabel*>(QStringLiteral("facts"))->text().indexOf(QStringLiteral("60")), -1);
        Accept(panel, {{"added", -1}});
    });
    EXPECT_EQ(status, "Changed bar to fit.") << Error();
    EXPECT_NEAR(Volume(LastBody()), 59.0 * 25.0, 1e-6);

    auto moved = session.ListFeatures()[1];
    moved.plane.origin.x = 140;
    ASSERT_TRUE(session.UpdateFeature(moved).ok);
    workspace.RefreshFromDocument();
    QTest::qWait(20); // For another time stamp
    const auto update = [&](QMessageBox::StandardButton answer) {
        QString question;
        QTimer::singleShot(0, [&question, answer]() {
            auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            ASSERT_NE(box, nullptr);
            question = box->informativeText();
            box->button(answer)->click();
        });
        Click(QStringLiteral("updateComponentsButton"));
        return question;
    };
    const auto contents = [&path]() {
        QFile file(path);
        EXPECT_TRUE(file.open(QIODevice::ReadOnly));
        return file.readAll();
    };
    const QByteArray old = contents();
    EXPECT_TRUE(update(QMessageBox::No).contains(QStringLiteral("bar.SPARK"))) << "names the file";
    EXPECT_EQ(contents(), old);
    EXPECT_NEAR(Volume(LastBody()), 59.0 * 25.0, 1e-6);
    EXPECT_NE(status.find("stay as they are"), std::string::npos) << status;
    EXPECT_FALSE(update(QMessageBox::Yes).isEmpty());
    EXPECT_NEAR(Volume(LastBody()), 99.0 * 25.0, 1e-6) << status << Error();
}

TEST_F(DesktopComponentTest, CutPartsTakesAPartThatPassesThrough) {
    const QString block = SaveBlock("block", 10);
    Place(block);
    Place(block, {{"x", 5}, {"y", 5}, {"z", 5}});
    const double whole = Volume("body_1");
    // Without a sketch, the panel asks for the cutting parts at once.
    ClickAndUse(QStringLiteral("cutPartsButton"), [&](QDialog& panel) {
        EXPECT_EQ(panel.findChild<QComboBox*>(QStringLiteral("cutWith"))->currentIndex(), 1);
        EXPECT_TRUE(panel.findChild<QComboBox*>(QStringLiteral("sketch"))->isHidden());
        panel.findChild<QToolButton*>(QStringLiteral("parts"))->click();
        Select("body_1");
        panel.findChild<QToolButton*>(QStringLiteral("cuttingParts"))->click();
        Select("body_2");
        Accept(panel);
    });
    const auto made = session.ListFeatures().back();
    ASSERT_EQ(made.type, FeatureType::CutParts) << status << Error();
    EXPECT_EQ(made.targetBodyId, "body_1");
    EXPECT_EQ(made.toolBodyIds, std::vector<std::string>{"body_2"});
    EXPECT_TRUE(made.referenceFeatureId.empty());
    EXPECT_LT(Volume("body_1"), whole - 1.0);
    EXPECT_NEAR(Volume("body_2"), whole, 1e-6);
}

TEST_F(DesktopComponentTest, CutPartsDrillsThroughSeveralParts) {
    const QString block = SaveBlock("block", 10);
    Place(block);
    Place(block, {{"x", 0}, {"z", 10}});
    FeatureNode sketch;
    sketch.type = FeatureType::Sketch;
    sketch.targetBodyId = "body_2";
    sketch.targetFaceId = Face("body_2", up);
    spark3d::document::SketchData lines;
    lines.points = {{1, {20, 15}}};
    spark3d::document::SketchCurve circle;
    circle.id = 2;
    circle.kind = spark3d::kernel::SketchCurveKind::Circle;
    circle.points = {1};
    circle.radius = 3.0;
    lines.curves = {circle};
    lines.nextId = 3;
    sketch.sketch = std::make_shared<const spark3d::document::SketchData>(lines);
    ASSERT_TRUE(session.AddFeature(sketch).ok);
    workspace.RefreshFromDocument();
    ClickAndUse(QStringLiteral("cutPartsButton"), [&](QDialog& panel) {
        panel.findChild<QToolButton*>(QStringLiteral("parts"))->click();
        Select("body_1");
        Select("body_2", true);
        Accept(panel);
    });
    const auto made = session.ListFeatures().back();
    ASSERT_EQ(made.type, FeatureType::CutParts) << status << Error();
    const double hole = 3.14159265358979 * 9.0 * 10.0;
    EXPECT_NEAR(Volume("body_1"), 12000.0 - hole, 1e-3);
    EXPECT_NEAR(Volume("body_2"), 12000.0 - hole, 1e-3);
    ASSERT_NE(Row(made.name.c_str()), nullptr);
}

} // namespace
