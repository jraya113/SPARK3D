#include "desktop_drawing_fixture.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/generators/library.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QAbstractItemView>

#include <vtkGenericOpenGLRenderWindow.h>

#include <set>
#include <string>

namespace {

class DesktopLibraryTest : public DesktopWorkspaceTest {
protected:
    static void Choose(QDialog& panel, const char* name, const QVariant& data) {
        auto* choice = panel.findChild<QComboBox*>(QString::fromLatin1(name));
        ASSERT_NE(choice, nullptr) << name;
        const int index = choice->findData(data);
        ASSERT_GE(index, 0) << name << " has no " << data.toString().toStdString();
        choice->setCurrentIndex(index);
    }
    static std::string Chosen(QDialog& panel, const char* name) {
        return panel.findChild<QComboBox*>(QString::fromLatin1(name))->currentData().toString().toStdString();
    }

    /// Opens the panel, chooses a type and hands the panel on. `inch` and the group follow from it.
    void PlaceStandard(const char* id, const std::function<void(QDialog&)>& use) {
        const auto* family = spark3d::generators::FindLibraryFamily(id);
        ASSERT_NE(family, nullptr);
        ClickAndUse(QStringLiteral("fastenerButton"), [&](QDialog& panel) {
            panel.findChild<QComboBox*>(QStringLiteral("units"))->setCurrentIndex(family->inch ? 1 : 0);
            Choose(panel, "group", static_cast<int>(family->group));
            Choose(panel, "family", QString::fromLatin1(id));
            use(panel);
        });
    }

    std::string PlateWithHole(double diameter) {
        const auto plate = AddBox(60, 60, 12);
        Select(Face(plate, {0, 0, 1}));
        ClickAndAccept(QStringLiteral("holeButton"), {{"diameter", diameter}, {"extent", 1}});
        return plate;
    }

    std::string Rim(const std::string& body, double height) {
        for (const auto& edge : session.ListEdges(body)) {
            if (edge.info.radius > 0.0 && std::abs(edge.info.center.z - height) < 1.0e-6) {
                return edge.id;
            }
        }
        return {};
    }
};

TEST_F(DesktopLibraryTest, LettersTypedInAListRunNoCommand) {
    workspace.show();
    ClickAndUse(QStringLiteral("fastenerButton"), [&](QDialog& panel) {
        const auto isTaken = [](QWidget* input, int key, const QString& text) {
            QKeyEvent asked(QEvent::ShortcutOverride, key, Qt::NoModifier, text);
            asked.ignore();
            QCoreApplication::sendEvent(input, &asked);
            return asked.isAccepted();
        };
        for (auto* choice : panel.findChildren<QComboBox*>()) {
            choice->setFocus();
            EXPECT_TRUE(isTaken(&panel, Qt::Key_S, QStringLiteral("s"))) << choice->objectName().toStdString();
            EXPECT_TRUE(isTaken(choice->view(), Qt::Key_S, QStringLiteral("s"))) << "the open list of " << choice->objectName().toStdString();
            EXPECT_TRUE(isTaken(choice->view(), Qt::Key_Home, {})) << choice->objectName().toStdString();
        }
        for (auto* number : panel.findChildren<QDoubleSpinBox*>()) {
            EXPECT_TRUE(isTaken(number->findChild<QLineEdit*>(), Qt::Key_S, QStringLiteral("s"))) << number->objectName().toStdString();
        }
        // The real thing: open the list and type.
        auto* group = panel.findChild<QComboBox*>(QStringLiteral("group"));
        group->showPopup();
        QTest::keyClicks(group->view(), QStringLiteral("S"));
        group->hidePopup();
        QCoreApplication::processEvents();
        EXPECT_TRUE(panel.isVisibleTo(&workspace));
        panel.reject();
    });
}

TEST_F(DesktopLibraryTest, EnterTakesTheMarkedEntryOfAnOpenList) {
    workspace.show();
    ClickAndUse(QStringLiteral("fastenerButton"), [&](QDialog& panel) {
        auto* group = panel.findChild<QComboBox*>(QStringLiteral("group"));
        ASSERT_GT(group->count(), 1);
        group->setCurrentIndex(0);
        group->showPopup();
        QTest::keyClick(group->view(), Qt::Key_Down);
        QTest::keyClick(group->view(), Qt::Key_Return);
        QCoreApplication::processEvents();
        EXPECT_EQ(group->currentIndex(), 1);
        EXPECT_FALSE(group->view()->isVisible());
        EXPECT_TRUE(panel.isVisibleTo(&workspace)) << "Enter belongs to the list, not to OK";
        panel.reject();
    });
}

TEST_F(DesktopLibraryTest, TheOuterEdgeOfAWasherGivesTheScrewOfItsHole) {
    PlaceStandard("iso-7089", [&](QDialog& panel) {
        Choose(panel, "size", QStringLiteral("M10"));
        Accept(panel);
    });
    const auto washer = session.ListBodies().at(0).id;
    std::string outer;
    for (const auto& edge : session.ListEdges(washer)) {
        outer = std::abs(edge.info.radius - 10.0) < 1.0e-6 ? edge.id : outer;
    }
    ASSERT_FALSE(outer.empty());
    PlaceStandard("iso-4762", [&](QDialog& panel) {
        Select(outer);
        EXPECT_EQ(Chosen(panel, "size"), "M10");
        panel.reject();
    });
}

TEST_F(DesktopLibraryTest, ALargerPartIsShownAsAWhole) {
    auto* view = new spark3d::viewport::ViewportWidget;
    workspace.AttachViewport(view);
    view->hide();
    view->resize(1000, 600);
    view->renderWindow()->SetSize(1000, 600);
    AddBox(20, 20, 20);
    view->SyncDocument(session);
    view->FitAll();
    ClickAndUse(QStringLiteral("fastenerButton"), [&](QDialog& panel) {
        QTest::qWait(300);
        const auto before = view->CaptureCameraState();
        auto* length = panel.findChild<QComboBox*>(QStringLiteral("length"));
        length->setCurrentIndex(length->count() - 1);
        QTest::qWait(300);
        EXPECT_EQ(view->CaptureCameraState(), before) << "another length leaves the view alone";
        Choose(panel, "group", static_cast<int>(spark3d::generators::LibraryGroup::Steel));
        EXPECT_TRUE(QTest::qWaitFor([&]() { return view->CaptureCameraState() != before; }, 10000));
        QTest::qWait(500);
        const auto shown = view->CaptureCameraState();
        panel.findChild<QDoubleSpinBox*>(QStringLiteral("cutLength"))->setValue(1100.0);
        QTest::qWait(500);
        EXPECT_EQ(view->CaptureCameraState(), shown);
        panel.reject();
    });
}

TEST_F(DesktopLibraryTest, PartsAreChosenByTypeSizeAndLength) {
    PlaceStandard("asme-b18.2.1-hex", [&](QDialog& panel) {
        Choose(panel, "size", QStringLiteral("1/2-13 UNC"));
        Choose(panel, "length", 2.0);
        Accept(panel);
    });
    ExpectAdded(FeatureType::Component, 1);
    const auto f = session.ListFeatures().at(0);
    EXPECT_EQ(f.componentFile, "library:asme-b18.2.1-hex?size=1/2-13 UNC&length=2");
    EXPECT_EQ(f.name, "Hex cap screw ASME B18.2.1 1/2-13 UNC x 2 in:1");
    EXPECT_NEAR(session.ListBodies()[0].bounds.min.z, -50.8, 1.0e-2);

    // The next one starts with the same part.
    ClickAndUse(QStringLiteral("fastenerButton"), [&](QDialog& panel) {
        EXPECT_EQ(Chosen(panel, "size"), "1/2-13 UNC");
        Accept(panel);
    });
    ExpectAdded(FeatureType::Component, 2);
    EXPECT_GT(session.ListBodies()[1].bounds.min.x, session.ListBodies()[0].bounds.max.x);
}

TEST_F(DesktopLibraryTest, ABoltAWasherAndANutFitOnAHole) {
    const auto plate = PlateWithHole(9);
    Select(Rim(plate, 12));
    PlaceStandard("iso-7089", [&](QDialog& panel) {
        EXPECT_EQ(Chosen(panel, "size"), "M8"); // Fits the hole
        Accept(panel);
    });
    const auto washer = LastBody();
    EXPECT_NEAR(session.ListBodies().back().bounds.min.z, 12.0, 1.0e-3);
    std::string rim;
    for (const auto& edge : session.ListEdges(washer)) {
        if (std::abs(edge.info.radius - 4.2) < 1.0e-6 && edge.info.center.z > 13.0) {
            rim = edge.id;
        }
    }
    Select(rim);
    PlaceStandard("iso-4017", [&](QDialog& panel) {
        EXPECT_EQ(Chosen(panel, "size"), "M8");
        Choose(panel, "length", 30.0);
        Accept(panel);
    });
    EXPECT_NEAR(session.ListBodies().back().bounds.min.z, 13.6 - 30.0, 1.0e-3);
    Select(Rim(plate, 0)); // Below the plate, so the nut hangs under it
    PlaceStandard("iso-4032", [&](QDialog& panel) { Accept(panel); });
    EXPECT_NEAR(session.ListBodies().back().bounds.max.z, 0.0, 1.0e-3);
    EXPECT_NEAR(session.ListBodies().back().bounds.min.z, -6.8, 1.0e-3);
    EXPECT_NEAR(0.5 * (session.ListBodies().back().bounds.min.x + session.ListBodies().back().bounds.max.x), 30.0, 1.0e-3);
}

TEST_F(DesktopLibraryTest, AScrewIsHeldInTheHoleThatWasPicked) {
    const auto plate = PlateWithHole(9);
    const std::string hole = session.ListFeatures().back().id;
    Select(Rim(plate, 12));
    PlaceStandard("iso-4017", [&](QDialog& panel) { Accept(panel); });
    ASSERT_EQ(session.ListFeatures().size(), 4u) << Error();
    const std::string screw = session.ListFeatures()[2].id;
    EXPECT_EQ(session.ListFeatures().back().type, FeatureType::Constraint);
    EXPECT_EQ(session.ListFeatures().back().name, "Insert1");
    const auto box = [&]() { return session.GetBodyBoundingBox(session.GetFeature(screw)->outputBodyId).value; };
    const auto away = [&]() { return std::hypot(0.5 * (box().min.x + box().max.x) - 30.0, 0.5 * (box().min.y + box().max.y) - 30.0); };
    EXPECT_NEAR(away(), 0.0, 1.0e-3);
    const double head = box().max.z;
    EXPECT_GT(head, 12.5);

    // It goes along with the hole.
    ASSERT_TRUE(session.SetParameter(hole, "offsetU", 8.0).ok);
    EXPECT_NEAR(away(), 8.0, 1.0e-3);
    EXPECT_NEAR(box().max.z, head, 1.0e-3);
    ASSERT_TRUE(session.SetParameter(hole, "offsetU", 0.0).ok);

    // Turning it over later is not taken back.
    const auto edit = [&](const std::function<void(QDialog&)>& use) {
        QTimer::singleShot(0, [&]() {
            auto* panel = OpenDialog();
            ASSERT_NE(panel, nullptr);
            use(*panel);
        });
        workspace.EditStep(screw);
    };
    edit([&](QDialog& panel) { Accept(panel, {{"turnOver", 1}}); });
    EXPECT_LT(box().min.z, 12.0) << Error();
    EXPECT_GT(box().max.z, 20.0) << "the shank points up";
    EXPECT_EQ(session.ListFeatures().size(), 4u);

    // Another place takes the place of the first one.
    edit([&](QDialog& panel) {
        panel.findChild<QToolButton*>(QStringLiteral("seat"))->click();
        Select(Rim(plate, 0));
        Accept(panel);
    });
    EXPECT_LT(box().min.z, -0.5) << "the head is below the plate " << Error();
    ASSERT_EQ(session.ListFeatures().size(), 4u);
    EXPECT_EQ(session.ListFeatures().back().toolFaceId, Rim(plate, 0));

    // It goes without a question about its constraint, and comes back with it.
    workspace.DeleteStep(screw);
    EXPECT_EQ(session.ListFeatures().size(), 2u) << Error();
    ASSERT_TRUE(session.Undo().ok);
    ASSERT_EQ(session.ListFeatures().size(), 4u);
    for (int i = 0; i < 5; ++i) { // Place, move twice, turn over, other seat
        ASSERT_TRUE(session.Undo().ok);
    }
    EXPECT_EQ(session.ListFeatures().size(), 2u) << "one step for the screw and its constraint";
}

TEST_F(DesktopLibraryTest, SteelTakesAnyLength) {
    PlaceStandard("steel-us-w", [&](QDialog& panel) {
        Choose(panel, "size", QStringLiteral("W8x31"));
        EXPECT_FALSE(panel.findChild<QComboBox*>(QStringLiteral("length"))->isVisibleTo(&panel));
        Accept(panel, {{"cutLength", 1234.5}});
    });
    ExpectAdded(FeatureType::Component, 1);
    EXPECT_NEAR(session.ListBodies()[0].bounds.SizeZ(), 1234.5, 1.0e-3);
}

TEST_F(DesktopLibraryTest, SizeLengthAndPlaceCanBeChangedLater) {
    PlaceStandard("iso-4762", [&](QDialog& panel) {
        Choose(panel, "size", QStringLiteral("M6"));
        Choose(panel, "length", 20.0);
        Accept(panel, {{"x", 10}});
    });
    const std::string id = session.ListFeatures().at(0).id;
    ASSERT_NE(Row("Socket head cap screw ISO 4762 M6 x 20:1"), nullptr);
    QTimer::singleShot(0, [&]() {
        auto* panel = OpenDialog();
        ASSERT_NE(panel, nullptr);
        EXPECT_EQ(Chosen(*panel, "size"), "M6");
        EXPECT_EQ(Chosen(*panel, "length"), "20");
        Choose(*panel, "size", QStringLiteral("M10"));
        Choose(*panel, "length", 45.0);
        Accept(*panel, {{"y", 7}});
    });
    workspace.EditStep(id);
    const auto f = session.ListFeatures().at(0);
    EXPECT_EQ(f.componentFile, "library:iso-4762?size=M10&length=45") << status;
    EXPECT_EQ(f.name, "Socket head cap screw ISO 4762 M10 x 45:1");
    EXPECT_NEAR(f.plane.origin.x, 10.0, 1.0e-6);
    EXPECT_NEAR(f.plane.origin.y, 7.0, 1.0e-6);
    EXPECT_NEAR(session.ListBodies()[0].bounds.min.z, -45.0, 1.0e-3);
}

TEST_F(DesktopLibraryTest, AThreadCanBeCutIntoTheSolid) {
    const auto modeled = [](QDialog& panel) { return panel.findChild<QCheckBox*>(QStringLiteral("modeled")); };
    PlaceStandard("iso-4017", [&](QDialog& panel) {
        Choose(panel, "size", QStringLiteral("M8"));
        Choose(panel, "length", 16.0);
        ASSERT_NE(modeled(panel), nullptr);
        EXPECT_FALSE(modeled(panel)->isChecked()) << "Threads are only shown at first";
        EXPECT_FALSE(modeled(panel)->isHidden());
        Accept(panel);
    });
    EXPECT_EQ(session.ListFeatures().at(0).componentFile, "library:iso-4017?size=M8&length=16");
    const int smooth = session.ListBodies()[0].faceCount;
    QTimer::singleShot(0, [&]() {
        auto* panel = OpenDialog();
        ASSERT_NE(panel, nullptr);
        modeled(*panel)->setChecked(true);
        Accept(*panel);
    });
    workspace.EditStep(session.ListFeatures().at(0).id);
    EXPECT_EQ(session.ListFeatures().at(0).componentFile, "library:iso-4017?size=M8&length=16&thread=modeled") << status;
    EXPECT_GT(session.ListBodies()[0].faceCount, smooth);
    // The box stays checked for the next part, but a washer has no thread.
    PlaceStandard("iso-7089", [&](QDialog& panel) {
        EXPECT_TRUE(modeled(panel)->isHidden());
        Accept(panel);
    });
    EXPECT_EQ(session.ListFeatures().at(1).componentFile.find("thread"), std::string::npos);
}

TEST_F(DesktopLibraryTest, FastenerStacksFindAndChangeAShortScrew) {
    Click(QStringLiteral("fastenerStackButton"));
    EXPECT_NE(Error().find("Content Center"), std::string::npos) << Error();
    const auto place = [&](const char* type, const QString& size, double length, double z, bool over) {
        PlaceStandard(type, [&](QDialog& panel) {
            Choose(panel, "size", size);
            if (length > 0.0) {
                Choose(panel, "length", length);
            }
            panel.findChild<QCheckBox*>(QStringLiteral("turnOver"))->setChecked(over);
            Accept(panel, {{"x", 0}, {"y", 0}, {"z", z}});
        });
    };
    place("iso-4017", QStringLiteral("M8"), 20.0, 0.0, false);
    place("iso-4032", QStringLiteral("M8"), 0.0, -18.0, true);
    ASSERT_EQ(session.ListFeatures().size(), 2u) << status;

    ClickAndUse(QStringLiteral("fastenerStackButton"), [&](QDialog& dialog) {
        auto* table = dialog.findChild<QTreeWidget*>(QStringLiteral("fastenerStackTable"));
        auto* use = dialog.findChild<QPushButton*>(QStringLiteral("fastenerStackUse"));
        ASSERT_EQ(table->topLevelItemCount(), 1);
        auto* row = table->topLevelItem(0);
        EXPECT_EQ(row->text(0), QStringLiteral("Hex head screw ISO 4017 M8 x 20:1"));
        EXPECT_EQ(row->text(5), QStringLiteral("30 mm"));
        EXPECT_TRUE(row->text(6).contains(QStringLiteral("Too short by 4.8 mm"))) << row->text(6).toStdString();
        EXPECT_FALSE(use->isEnabled());
        row->setSelected(true);
        EXPECT_TRUE(use->isEnabled());
        use->click();
        ASSERT_EQ(table->topLevelItemCount(), 1);
        EXPECT_EQ(table->topLevelItem(0)->text(0), QStringLiteral("Hex head screw ISO 4017 M8 x 30:1"));
        EXPECT_FALSE(table->topLevelItem(0)->text(6).contains(QStringLiteral("Too short")));
        dialog.reject();
    });
    EXPECT_NEAR(session.ListBodies()[0].bounds.min.z, -30.0, 1.0e-3);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_NEAR(session.ListBodies()[0].bounds.min.z, -20.0, 1.0e-3);
}

TEST_F(DesktopLibraryTest, EveryTypeCanBeChosen) {
    ClickAndUse(QStringLiteral("fastenerButton"), [&](QDialog& panel) {
        auto* units = panel.findChild<QComboBox*>(QStringLiteral("units"));
        auto* group = panel.findChild<QComboBox*>(QStringLiteral("group"));
        auto* family = panel.findChild<QComboBox*>(QStringLiteral("family"));
        auto* size = panel.findChild<QComboBox*>(QStringLiteral("size"));
        std::set<std::string> types; // Hobby parts are there with both units.
        for (int u = 0; u < units->count(); ++u) {
            units->setCurrentIndex(u);
            for (int g = 0; g < group->count(); ++g) {
                group->setCurrentIndex(g);
                for (int f = 0; f < family->count(); ++f) {
                    family->setCurrentIndex(f);
                    const auto* now = spark3d::generators::FindLibraryFamily(Chosen(panel, "family"));
                    ASSERT_NE(now, nullptr);
                    EXPECT_EQ(static_cast<std::size_t>(size->count()), now->sizes.size()) << now->id;
                    types.insert(now->id);
                }
            }
        }
        EXPECT_EQ(types.size(), spark3d::generators::LibraryFamilies().size());
        panel.reject();
    });
}

TEST_F(DesktopLibraryTest, ChangingTheUnitsKeepsLengthsRound) {
    PlaceStandard("steel-ipe", [&](QDialog& panel) { // 1000 mm
        Choose(panel, "size", QStringLiteral("IPE 100"));
        panel.findChild<QComboBox*>(QStringLiteral("units"))->setCurrentIndex(1);
        Accept(panel);
    });
    const auto steel = spark3d::generators::ReadLibraryKey(session.ListFeatures().at(0).componentFile);
    ASSERT_TRUE(steel);
    EXPECT_TRUE(steel->family.starts_with("steel-us-")) << steel->family;
    EXPECT_EQ(steel->length, std::round(steel->length));

    PlaceStandard("iso-4017", [&](QDialog& panel) {
        Choose(panel, "size", QStringLiteral("M8"));
        Choose(panel, "length", 25.0);
        panel.findChild<QComboBox*>(QStringLiteral("units"))->setCurrentIndex(1);
        EXPECT_NEAR(panel.findChild<QComboBox*>(QStringLiteral("length"))->currentData().toDouble(), 1.0, 0.26);
        panel.reject();
    });
}

TEST_F(DesktopLibraryTest, AStandardPartHasNoFileToOpen) {
    PlaceStandard("iso-4017", [&](QDialog& panel) { Accept(panel); });
    Select(LastBody());
    Click(QStringLiteral("openPartButton"));
    EXPECT_NE(Error().find("no file to open"), std::string::npos) << Error();
    EXPECT_EQ(session.ListFeatures().size(), 1u);
}

TEST_F(DesktopLibraryTest, SectionsLeaveStandardPartsWhole) {
    AddBox(60, 60, 12);
    PlaceStandard("iso-4017", [&](QDialog& panel) { Accept(panel); });
    ASSERT_EQ(session.ListBodies().size(), 2U);
    const auto bolt = session.ListBodies().back().id;
    spark3d::drawing::Model::patience = std::chrono::seconds(60);
    auto* ribbon = workspace.findChild<QTabWidget*>(QStringLiteral("InventorRibbon"));
    for (int i = 0; i < ribbon->count(); ++i) {
        if (ribbon->tabText(i) == QStringLiteral("Drawing")) {
            ribbon->setCurrentIndex(i);
            break;
        }
    }
    ClickAndAccept(QStringLiteral("baseViewsButton"), {{"orientation", 4}, {"scale", 6}});
    auto& canvas = *workspace.findChild<DrawingCanvas*>(QStringLiteral("drawingCanvas"));
    ASSERT_EQ(canvas.CurrentSheet().views.size(), 1U) << refusal;
    EXPECT_EQ(canvas.CurrentModel().StayingWhole(), std::vector<std::string>{bolt});
}

} // namespace
