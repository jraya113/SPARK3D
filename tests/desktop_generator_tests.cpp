#include "background_work.hpp"
#include "desktop_test_fixture.hpp"
#include "sketch_model_fixture.hpp"
#include "spark3d/document/noted_threads.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <map>
#include <QThread>
#include <QTimer>
#include <QScrollArea>
#include <QScrollBar>
#include <QTest>
#include <QWindow>

namespace {

class DesktopGeneratorTest : public DesktopWorkspaceTest {
protected:
    QString Facts(QDialog& panel) {
        auto* note = panel.findChild<QLabel*>(QStringLiteral("facts"));
        return note ? note->text() : QString();
    }
    std::string NameOf(const std::string& body) const {
        for (const auto& b : session.ListBodies()) {
            if (b.id == body) {
                return b.name;
            }
        }
        return {};
    }
};

TEST_F(DesktopGeneratorTest, GearsAreMadeAndShowTheirCenterDistance) {
    ClickAndUse("gearsButton", [&](QDialog& panel) {
        EXPECT_TRUE(Facts(panel).contains("60 mm")) << Facts(panel).toStdString();
        panel.findChild<QDoubleSpinBox*>("teeth2")->setValue(30);
        EXPECT_TRUE(Facts(panel).contains("50 mm")) << Facts(panel).toStdString();
        Accept(panel, {{"width", 10}});
    });
    ExpectAdded(FeatureType::GearPair, 1);
    EXPECT_EQ(session.ListBodies().size(), 2U);
    EXPECT_NE(Row(session.ListFeatures().back().name), nullptr);
}

TEST_F(DesktopGeneratorTest, LongPanelScrollsAndKeepsItsButtonsInSight) {
    workspace.resize(1200, 700);
    workspace.show();
    QApplication::processEvents();
    ClickAndUse("gearsButton", [&](QDialog& panel) {
        QApplication::processEvents();
        auto* scroll = panel.findChild<QScrollArea*>("panelScroll");
        ASSERT_NE(scroll, nullptr);
        EXPECT_LT(scroll->height(), scroll->widget()->height());
        EXPECT_LE(panel.geometry().bottom(), panel.parentWidget()->height());
        auto* ok = panel.findChild<QPushButton*>("okButton");
        EXPECT_TRUE(panel.rect().contains(ok->geometry()));

        // The wheel over a value that isn't in use scrolls, and leaves the value alone.
        auto* y = panel.findChild<QDoubleSpinBox*>("y");
        ASSERT_NE(y, nullptr);
        ASSERT_FALSE(y->hasFocus());
        const QPoint at = y->mapTo(&workspace, QPoint(5, 5));
        QTest::wheelEvent(workspace.windowHandle(), at, {0, -120});
        QApplication::processEvents();
        EXPECT_DOUBLE_EQ(y->value(), 0.0);
        EXPECT_GT(scroll->verticalScrollBar()->value(), 0);
        panel.reject();
    });
}

TEST_F(DesktopGeneratorTest, AMessageDoesNotMoveTheFieldsOfALongPanel) {
    workspace.show();
    for (const int height : {700, 760, 820, 880, 940}) {
        workspace.resize(1200, height);
        QApplication::processEvents();
        ClickAndUse("gearsButton", [&](QDialog& panel) {
            QTest::qWait(50);
            auto* scroll = panel.findChild<QScrollArea*>("panelScroll");
            const auto places = [&]() {
                std::map<std::string, int> out;
                for (const auto* field : panel.findChildren<QAbstractSpinBox*>()) {
                    if (field->isVisible()) {
                        out[field->objectName().toStdString()] = field->mapTo(&workspace, QPoint()).y();
                    }
                }
                return out;
            };
            auto* bore = panel.findChild<QDoubleSpinBox*>("bore2");
            auto* hub = panel.findChild<QDoubleSpinBox*>("hubDiameter2");
            const auto type = [&](const QString& text) {
                bore->setFocus();
                bore->selectAll();
                QTest::keyClicks(bore, text);
                hub->setFocus();
                QTest::qWait(50);
            };
            scroll->verticalScrollBar()->setValue(scroll->verticalScrollBar()->maximum());
            bore->setFocus();
            QTest::qWait(50);
            const auto before = places();
            type(QStringLiteral("abc"));
            EXPECT_FALSE(panel.findChild<QLabel*>("panelMessage")->isHidden()) << height;
            EXPECT_EQ(places(), before) << height << ": the message has come";
            scroll->verticalScrollBar()->setValue(scroll->verticalScrollBar()->maximum());
            const auto scrolled = places();
            type(QStringLiteral("0")); // As before, so that nothing else in the panel changes
            EXPECT_TRUE(panel.findChild<QLabel*>("panelMessage")->text().isEmpty()) << height;
            EXPECT_EQ(places(), scrolled) << height << ": the message has gone";
            panel.reject();
        });
    }
}

TEST_F(DesktopGeneratorTest, ShaftShowsOneSectionAtATime) {
    ClickAndUse("shaftButton", [&](QDialog& panel) {
        auto* first = panel.findChild<QDoubleSpinBox*>("diameter1");
        auto* second = panel.findChild<QDoubleSpinBox*>("diameter2");
        EXPECT_TRUE(first->isVisibleTo(&panel));
        EXPECT_FALSE(second->isVisibleTo(&panel));
        panel.findChild<QComboBox*>("section")->setCurrentIndex(1);
        EXPECT_FALSE(first->isVisibleTo(&panel));
        EXPECT_TRUE(second->isVisibleTo(&panel));
        Accept(panel, {{"count", 2}, {"diameter1", 25}, {"length1", 50}, {"key1", 30}, {"diameter2", 20}, {"keys", 1}});
    });
    ExpectAdded(FeatureType::Shaft, 1);
    EXPECT_FALSE(session.ListFeatures().back().parameters.contains("diameter3"));
    EXPECT_EQ(session.ListBodies().size(), 2U);
}

TEST_F(DesktopGeneratorTest, BearingTakesTheSizeOfTheShaft) {
    ClickAndAccept("shaftButton", {{"count", 1}, {"diameter1", 35}});
    ExpectAdded(FeatureType::Shaft, 1);
    Select(RoundFace(LastBody()));
    ClickAndAccept("bearingButton", {{"offset", 5}});
    ExpectAdded(FeatureType::Bearing, 2);
    EXPECT_EQ(NameOf(LastBody()), "Bearing 6207");
}

TEST_F(DesktopGeneratorTest, EveryKindOfSpringHasFacts) {
    for (int kind = 0; kind < 4; ++kind) {
        ClickAndUse("springButton", [&](QDialog& panel) {
            panel.findChild<QComboBox*>("type")->setCurrentIndex(kind);
            EXPECT_FALSE(Facts(panel).isEmpty()) << kind;
            Accept(panel, kind == 3 ? std::map<QString, double>{} : std::map<QString, double>{{"turns", 3}});
        });
        ExpectAdded(FeatureType::Spring, static_cast<std::size_t>(kind) + 1);
    }
}

TEST_F(DesktopGeneratorTest, ASpringIsPressedBetweenTwoFaces) {
    const auto lower = AddBox(40, 40, 10);
    const auto upper = AddBox(40, 40, 10, {0, 0, 50});
    Select(Face(lower, up));
    ClickAndUse("springButton", [&](QDialog& panel) {
        const auto before = Facts(panel);
        panel.findChild<QToolButton*>("endFace")->click();
        Select(Face(upper, Vec3{0, 0, -1}));
        EXPECT_NE(Facts(panel), before);
        EXPECT_TRUE(Facts(panel).contains("40")) << Facts(panel).toStdString();
        Accept(panel, {});
    });
    ExpectAdded(FeatureType::Spring, 3);
    const auto spring = session.ListFeatures().back();
    EXPECT_EQ(spring.targetBodyId, lower);
    EXPECT_EQ(spring.toolBodyId, upper);
    const auto box = spark3d::kernel::KernelAdapter::ComputeBoundingBox(session.GetBodyShape(spring.outputBodyId).value).value;
    EXPECT_NEAR(box.max.z, 50.0, 0.05);
}

TEST_F(DesktopGeneratorTest, BoltedJointJoinsTwoPlates) {
    const auto lower = AddBox(60, 40, 10);
    const auto upper = AddBox(60, 40, 12, {0, 0, 10});
    const double before = Volume(lower);
    Select(Face(upper, up));
    ClickAndAccept("boltedJointButton", {{"size", 3}});
    ExpectAdded(FeatureType::BoltedJoint, 3);
    EXPECT_LT(Volume(lower), before);
    EXPECT_EQ(session.ListBodies().size(), 6U);
    EXPECT_NE(NameOf(session.ListFeatures().back().outputBodyId).find("M6"), std::string::npos);
}

TEST_F(DesktopGeneratorTest, BoltsGoToThePointsOfASketchOnAFace) {
    const auto plate = AddBox(60, 40, 10);
    FeatureNode sketch;
    sketch.type = FeatureType::Sketch;
    spark3d::tests::Drawing drawing;
    drawing.Point({10, 5});
    drawing.Point({25, 15});
    sketch.sketch = std::make_shared<const spark3d::document::SketchData>(drawing.Data());
    sketch.targetBodyId = plate;
    sketch.targetFaceId = Face(plate, up);
    const auto made = session.AddFeature(sketch);
    ASSERT_TRUE(made.ok) << made.error;
    workspace.RefreshFromDocument();
    const double before = Volume(plate);
    ClickAndUse("boltedJointButton", [&](QDialog& panel) {
        EXPECT_EQ(panel.findChild<QComboBox*>("place")->currentIndex(), 1);
        EXPECT_TRUE(panel.findChild<QToolButton*>("face")->isVisibleTo(&panel));
        Accept(panel, {});
    });
    const auto joint = session.ListFeatures().back();
    ASSERT_EQ(joint.type, FeatureType::BoltedJoint) << Error();
    EXPECT_EQ(joint.referenceFeatureId, made.affectedFeatureIds.at(0));
    EXPECT_EQ(joint.targetFaceId, sketch.targetFaceId);
    EXPECT_LT(Volume(plate), before);
    EXPECT_EQ(session.ListBodies().size(), 9U); // Two bolts, each with two washers and a nut
}

TEST_F(DesktopGeneratorTest, ThreadsOfABoltedJointCanBeCutIntoTheSolids) {
    AddBox(60, 40, 10);
    const auto upper = AddBox(60, 40, 12, {0, 0, 10});
    Select(Face(upper, up));
    ClickAndUse("boltedJointButton", [&](QDialog& panel) {
        auto* modeled = panel.findChild<QCheckBox*>("modeled");
        ASSERT_NE(modeled, nullptr);
        EXPECT_FALSE(modeled->isChecked());
        modeled->setChecked(true);
        Accept(panel, {{"size", 3}});
    });
    ExpectAdded(FeatureType::BoltedJoint, 3);
    EXPECT_EQ(session.ListFeatures().back().parameters.at(spark3d::document::param::kModeled), 1.0);
    const auto threads = spark3d::document::NotedThreads(session);
    EXPECT_EQ(threads.size(), 2U) << "the screw and the nut";
    for (const auto& [body, own] : threads) {
        EXPECT_TRUE(own.at(0).isCut) << body;
    }
}

TEST_F(DesktopGeneratorTest, ABoltIsMeasuredFromEdgesAndTakesThePlatesBelow) {
    const auto lower = AddBox(60, 40, 10);
    const auto upper = AddBox(60, 40, 12, {0, 0, 10});
    const auto aside = AddBox(10, 10, 10, {100, 0, 0});
    const double before = Volume(aside);
    Select(Face(upper, up));
    ClickAndUse("boltedJointButton", [&](QDialog& panel) {
        Select(EdgeAt(upper, {30, 0, 12}), true);
        EXPECT_NEAR(panel.findChild<QDoubleSpinBox*>("edgeDistance1")->value(), 20.0, 1.0e-6);
        EXPECT_FALSE(panel.findChild<QDoubleSpinBox*>("offsetU")->isVisibleTo(&panel));
        Select(EdgeAt(upper, {0, 20, 12}), true);
        Accept(panel, {{"edgeDistance1", 12}, {"edgeDistance2", 15}});
    });
    const auto bolt = session.ListFeatures().back();
    ASSERT_EQ(bolt.type, FeatureType::BoltedJoint) << Error();
    EXPECT_EQ(bolt.toolBodyIds, std::vector<std::string>{lower});
    const auto box = session.GetBodyBoundingBox(bolt.outputBodyId).value;
    const auto corner = session.GetBodyBoundingBox(upper).value.min;
    EXPECT_NEAR(0.5 * (box.min.x + box.max.x) - corner.x, 15.0, 1.0e-3);
    EXPECT_NEAR(0.5 * (box.min.y + box.max.y) - corner.y, 12.0, 1.0e-3);
    EXPECT_DOUBLE_EQ(Volume(aside), before);
}

TEST_F(DesktopGeneratorTest, InchBoltsShowTheirGrades) {
    AddBox(60, 40, 10);
    const auto upper = AddBox(60, 40, 12, {0, 0, 10});
    Select(Face(upper, up));
    ClickAndUse("boltedJointButton", [&](QDialog& panel) {
        auto* size = panel.findChild<QComboBox*>("size");
        auto* grade = panel.findChild<QComboBox*>("grade");
        EXPECT_EQ(size->currentText(), "M8");
        EXPECT_EQ(grade->itemText(1), "10.9");
        size->setCurrentIndex(size->findText("1/4-20 UNC"));
        EXPECT_EQ(grade->itemText(1), "SAE grade 8");
        Accept(panel, {});
    });
    ExpectAdded(FeatureType::BoltedJoint, 3);
    EXPECT_NE(NameOf(session.ListFeatures().back().outputBodyId).find("1/4-20 UNC"), std::string::npos);
}

TEST_F(DesktopGeneratorTest, ImpossiblePartsAreRefused) {
    ClickAndAccept("shaftButton", {{"bore", 50}});
    EXPECT_NE(Error().find("bore"), std::string::npos) << Error();
    EXPECT_TRUE(session.ListFeatures().empty());
    ClickAndUse("springButton", [&](QDialog& panel) {
        Accept(panel, {{"length", 5}});
    });
    EXPECT_NE(refusal.find("too short"), std::string::npos) << refusal;
}

TEST_F(DesktopGeneratorTest, EveryKindOfDriveIsMade) {
    for (int kind = 0; kind < 3; ++kind) {
        ClickAndUse("beltButton", [&](QDialog& panel) {
            panel.findChild<QComboBox*>("type")->setCurrentIndex(kind);
            EXPECT_TRUE(Facts(panel).contains("Center distance")) << Facts(panel).toStdString();
            Accept(panel, {{"distance", 200}, {"links", 0}});
        });
        ExpectAdded(FeatureType::BeltDrive, static_cast<std::size_t>(kind) + 1);
        EXPECT_EQ(session.ListBodies().size(), 3U * static_cast<std::size_t>(kind + 1));
    }
    EXPECT_NE(NameOf(session.ListFeatures().back().outputBodyId).find("Sprocket 08B"), std::string::npos);
    EXPECT_NE(NameOf(LastBody()).find("links"), std::string::npos) << NameOf(LastBody());
}

TEST_F(DesktopGeneratorTest, OnlyTheBeltWithoutItsPulleys) {
    ClickAndAccept("beltButton", {{"make", 2}});
    ExpectAdded(FeatureType::BeltDrive, 1);
    ASSERT_EQ(session.ListBodies().size(), 1U);
    EXPECT_NE(NameOf(LastBody()).find("V-belt SPA"), std::string::npos) << NameOf(LastBody());
}

TEST_F(DesktopGeneratorTest, TrackStandsUprightWithItsWheelsLinksAndPins) {
    ClickAndUse("trackButton", [&](QDialog& panel) {
        EXPECT_TRUE(Facts(panel).contains("30 links")) << Facts(panel).toStdString();
        EXPECT_TRUE(Facts(panel).contains("Drive diameter")) << Facts(panel).toStdString();
        panel.findChild<QComboBox*>("pad")->setCurrentIndex(0);
        EXPECT_FALSE(panel.findChild<QWidget*>("padHeight")->isVisibleTo(&panel));
        Accept(panel, {{"pad", 3}, {"bore", 4}});
    });
    ExpectAdded(FeatureType::Track, 1);
    ASSERT_EQ(session.ListBodies().size(), 3U);
    EXPECT_EQ(NameOf(session.ListFeatures().back().outputBodyId), "Track wheel, 10 teeth");
    const auto box = session.ListBodies().back().bounds;
    EXPECT_GT(box.SizeX(), 120.0);
    EXPECT_NEAR(box.SizeY(), 25.0, 0.1) << "The axes of the wheels lie along Y";

    ClickAndUse("trackButton", [&](QDialog& panel) {
        panel.findChild<QComboBox*>("make")->setCurrentIndex(3);
        EXPECT_FALSE(panel.findChild<QWidget*>("distance")->isVisibleTo(&panel));
        Accept(panel, {});
    });
    EXPECT_EQ(session.ListBodies().size(), 5U);
}

TEST_F(DesktopGeneratorTest, EveryKindOfCamIsMadeAndWarnsOfSteepOnes) {
    for (int kind = 0; kind < 3; ++kind) {
        ClickAndUse("camButton", [&](QDialog& panel) {
            panel.findChild<QComboBox*>("type")->setCurrentIndex(kind);
            EXPECT_TRUE(Facts(panel).contains("pressure angle")) << Facts(panel).toStdString();
            panel.findChild<QDoubleSpinBox*>("rise")->setValue(20);
            EXPECT_TRUE(Facts(panel).contains("jam")) << Facts(panel).toStdString();
            Accept(panel, {{"rise", 120}});
        });
        ExpectAdded(FeatureType::Cam, static_cast<std::size_t>(kind) + 1);
    }
    EXPECT_EQ(session.ListBodies().size(), 3U);
}

TEST_F(DesktopGeneratorTest, SplineGoesOnAShaftAndIntoAHub) {
    ClickAndAccept("shaftButton", {{"count", 1}, {"diameter1", 26}, {"length1", 60}});
    const auto shaft = LastBody();
    const double before = Volume(shaft);
    Select(RoundFace(shaft));
    ClickAndUse("splineButton", [&](QDialog& panel) {
        EXPECT_EQ(panel.findChild<QComboBox*>("size")->currentText(), "6 x 23 x 26");
        EXPECT_TRUE(Facts(panel).contains("The shaft is 26 mm")) << Facts(panel).toStdString();
        Accept(panel, {{"length", 30}});
    });
    ExpectAdded(FeatureType::SplineCut, 2);
    EXPECT_LT(Volume(shaft), before - 500.0);
    EXPECT_GT(Volume(shaft), 0.8 * before);

    ClickAndAccept("camButton", {{"bore", 23}});
    const auto hub = LastBody();
    const double solid = Volume(hub);
    const auto shape = session.GetBodyShape(hub);
    std::string wall;
    for (const auto& f : session.ListFaces(hub)) {
        const auto index = session.ResolveFaceIndex(hub, f.id);
        const auto cylinder = spark3d::kernel::DescribeCylinderFace(shape.value, *index);
        if (cylinder && std::abs(cylinder.value.radius - 11.5) < 1e-6) {
            wall = f.id;
        }
    }
    ASSERT_FALSE(wall.empty());
    Select(wall);
    ClickAndUse("splineButton", [&](QDialog& panel) {
        EXPECT_EQ(panel.findChild<QComboBox*>("size")->currentText(), "6 x 23 x 26");
        EXPECT_TRUE(Facts(panel).contains("The hole is 23 mm")) << Facts(panel).toStdString();
        Accept(panel);
    });
    ExpectAdded(FeatureType::SplineCut, 4);
    EXPECT_LT(Volume(hub), solid - 50.0);
}

TEST_F(DesktopGeneratorTest, SplineRefusesAShaftThatIsTooThin) {
    ClickAndAccept("shaftButton", {{"count", 1}, {"diameter1", 20}});
    Select(RoundFace(LastBody()));
    ClickAndUse("splineButton", [&](QDialog& panel) {
        auto* size = panel.findChild<QComboBox*>("size");
        size->setCurrentIndex(size->findText("6 x 23 x 26"));
        Accept(panel);
    });
    EXPECT_NE(Error().find("too thin"), std::string::npos) << Error();
    EXPECT_EQ(session.ListFeatures().size(), 1U);
}

TEST_F(DesktopGeneratorTest, ORingLiesInItsGrooveOnAShaftAndAFlatFace) {
    ClickAndAccept("shaftButton", {{"count", 1}, {"diameter1", 30}, {"length1", 50}});
    const auto shaft = LastBody();
    const double before = Volume(shaft);
    Select(RoundFace(shaft));
    ClickAndUse("oRingButton", [&](QDialog& panel) {
        EXPECT_TRUE(Facts(panel).contains("Pressed together")) << Facts(panel).toStdString();
        Accept(panel, {{"type", 1}, {"offset", 10}});
    });
    ExpectAdded(FeatureType::ORing, 2);
    EXPECT_EQ(session.ListBodies().size(), 2U);
    EXPECT_LT(Volume(shaft), before);
    EXPECT_NE(NameOf(session.ListFeatures().back().outputBodyId).find("O-ring"), std::string::npos);

    const auto plate = AddBox(80, 80, 10, {100, 0, 0});
    const double full = Volume(plate);
    Select(Face(plate, up));
    ClickAndAccept("oRingButton", {{"diameter", 50}, {"size", 0}});
    ExpectAdded(FeatureType::ORing, 4);
    EXPECT_LT(Volume(plate), full - 100.0);
    EXPECT_NE(NameOf(session.ListFeatures().back().outputBodyId).find("x 1.78"), std::string::npos);
}

TEST_F(DesktopGeneratorTest, LongWorkSaysSoWhileTheProgramGoesOn) {
    int said = 0;
    bool isAnswering = false;
    QTimer::singleShot(300, &workspace, [&]() { isAnswering = true; });
    spark3d::ui::desktop::WorkAside([]() { QThread::msleep(600); }, [&]() { ++said; });
    EXPECT_EQ(said, 1);
    EXPECT_TRUE(isAnswering);
    spark3d::ui::desktop::WorkAside([]() {}, [&]() { ++said; });
    EXPECT_EQ(said, 1) << "nothing to say about quick work";
}

} // namespace
