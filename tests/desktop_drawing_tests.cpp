#include "desktop_drawing_fixture.hpp"
#include "spark3d/ui/sheets/drawn_document.hpp"

#include <QFrame>

#include <QPlainTextEdit>
#include <QShortcut>
#include <QTabBar>

namespace {

TEST_F(DesktopDrawingTest, BaseViewPlacesOneView) {
    ClickAndAccept(QStringLiteral("baseViewsButton"));
    ASSERT_EQ(TheSheet().views.size(), 1U) << refusal;
    EXPECT_TRUE(workspace.IsModified());
    // The next one has the same scale.
    const double scale = TheSheet().views.front().scale;
    ClickAndAccept(QStringLiteral("baseViewsButton"));
    ASSERT_EQ(TheSheet().views.size(), 2U);
    EXPECT_DOUBLE_EQ(TheSheet().views.back().scale, scale);
}

TEST_F(DesktopDrawingTest, ClicksBesideTheBaseViewAddOthers) {
    ClickAndUse(QStringLiteral("baseViewsButton"), [&](QDialog& panel) {
        EXPECT_TRUE(TheSheet().views.empty()) << "nothing is there before the user accepts";
        const Vec2 base = Canvas().CurrentPlacing()->base;
        Move({base.u + 150, base.v});
        EXPECT_TRUE(Canvas().CurrentPlacing()->next) << "the view under the mouse is shown";
        Move(base);
        EXPECT_FALSE(Canvas().CurrentPlacing()->next);
        ClickBeside(150, 0);
        ClickBeside(140, 5); // There is one from this side already.
        EXPECT_EQ(Canvas().CurrentPlacing()->others.size(), 1U);
        ClickBeside(140, 90);
        ClickBeside(0, 90);
        QTest::keyClick(&Canvas(), Qt::Key_Backspace); // Takes the last one back.
        ClickBeside(0, 90);
        // The others come along, and one of them alone stays in line.
        const Vec2 now = Canvas().CurrentPlacing()->base;
        Drag(now, {now.u - 30, now.v - 10});
        EXPECT_NEAR(Canvas().CurrentPlacing()->base.u, base.u - 30, 0.5);
        const Vec2 side = Canvas().CurrentPlacing()->others[0].at;
        Drag(side, {side.u + 10, side.v + 20});
        Accept(panel);
    });
    const auto& views = TheSheet().views;
    ASSERT_EQ(views.size(), 4U) << refusal;
    EXPECT_NEAR(views[1].at.v, views[0].at.v, 1.0e-9);
    EXPECT_NEAR(views[1].frame.right.y, 1.0, 1.0e-9) << "from the right side, in third angle";
    EXPECT_TRUE(views[2].pictorial);
    EXPECT_NEAR(views[3].at.u, views[0].at.u, 1.0e-9);
    EXPECT_NEAR(views[3].frame.up.y, 1.0, 1.0e-9) << "from above";
    Run("edit.undo");
    EXPECT_TRUE(TheSheet().views.empty()) << "one step for all of them";
}

TEST_F(DesktopDrawingTest, TheAutomaticScaleCountsTheViewsBeside) {
    ClickAndUse(QStringLiteral("baseViewsButton"), [&](QDialog& panel) {
        ClickBeside(75, 0);
        ClickBeside(0, 45);
        Accept(panel);
    });
    const auto& views = TheSheet().views;
    ASSERT_EQ(views.size(), 3U) << refusal;
    EXPECT_LT(views[0].scale, 2.0) << "at 2:1, 120 mm and 80 mm do not fit beside each other";
    for (std::size_t i = 0; i < views.size(); ++i) {
        const auto one = *Canvas().CurrentModel().Geometry(TheSheet(), views[i]);
        for (std::size_t k = 0; k < i; ++k) {
            const auto other = *Canvas().CurrentModel().Geometry(TheSheet(), views[k]);
            const Vec2 low = At(views[i].id, one.low.u, one.low.v);
            const Vec2 high = At(views[i].id, one.high.u, one.high.v);
            const Vec2 from = At(views[k].id, other.low.u, other.low.v);
            const Vec2 to = At(views[k].id, other.high.u, other.high.v);
            EXPECT_FALSE(low.u < to.u && from.u < high.u && low.v < to.v && from.v < high.v) << i << " on " << k;
        }
    }
}

TEST_F(DesktopDrawingTest, TheCubeTurnsTheBaseView) {
    const auto press = [this](std::size_t part) {
        const auto cube = Canvas().CubeOfPlacing();
        ASSERT_LT(part, cube.size());
        ClickAt(Canvas().FromScreen(cube[part].second.center()));
    };
    ClickAndUse(QStringLiteral("baseViewsButton"), [&](QDialog& panel) {
        auto* side = panel.findChild<QComboBox*>(QStringLiteral("orientation"));
        press(2); // The arrow on the right
        EXPECT_EQ(side->currentText(), QStringLiteral("Right"));
        press(1);
        EXPECT_EQ(side->currentText(), QStringLiteral("Front"));
        press(3); // Above
        EXPECT_EQ(side->currentText(), QStringLiteral("Top"));
        press(6); // Clockwise
        EXPECT_EQ(side->currentText(), QStringLiteral("Turned"));
        EXPECT_TRUE(Canvas().CurrentPlacing()->others.empty()) << "the cube is not a place for a view";
        QTest::keyClick(&Canvas(), Qt::Key_Return);
    });
    ASSERT_EQ(TheSheet().views.size(), 1U) << refusal;
    EXPECT_NEAR(TheSheet().views[0].frame.right.y, 1.0, 1.0e-9);
    EXPECT_NEAR(TheSheet().views[0].frame.up.x, -1.0, 1.0e-9);
    // The same while a view is edited. It can be moved, and more views can be added.
    const int id = TheSheet().views[0].id;
    const Vec2 before = TheSheet().views[0].at;
    WithPanel([&]() { emit Canvas().EditRequested(id); }, [&](QDialog& panel) {
        EXPECT_EQ(panel.findChild<QComboBox*>(QStringLiteral("orientation"))->currentText(), QStringLiteral("Turned"));
        const Vec2 base = Canvas().CurrentPlacing()->base;
        Drag(base, {base.u - 40, base.v});
        ClickBeside(150, 0);
        Accept(panel);
    });
    ASSERT_EQ(TheSheet().views.size(), 2U) << refusal;
    EXPECT_NEAR(TheSheet().views[0].at.u, before.u - 40, 0.5);
    EXPECT_EQ(TheSheet().views[1].parent, id);
    EXPECT_NEAR(TheSheet().views[1].at.v, TheSheet().views[0].at.v, 1.0e-9);
}

TEST_F(DesktopDrawingTest, EscapeLeavesTheSheetAsItWas) {
    ClickAndUse(QStringLiteral("baseViewsButton"), [&](QDialog&) {
        ClickBeside(150, 0);
        QTest::keyClick(&Canvas(), Qt::Key_Escape);
    });
    EXPECT_TRUE(TheSheet().views.empty());
    EXPECT_FALSE(Canvas().CurrentPlacing());
}

TEST_F(DesktopDrawingTest, ViewsAppearWhenTheyAreFinished) {
    spark3d::drawing::Model::patience = std::chrono::milliseconds(0);
    auto* progress = Canvas().findChild<QFrame*>(QStringLiteral("drawingProgress"));
    auto* button = Canvas().findChild<QPushButton*>(QStringLiteral("drawingProgressButton"));
    ASSERT_TRUE(progress && button);
    EXPECT_TRUE(progress->isHidden());
    Canvas().CurrentModel().Stop();
    AddFourViews();
    ASSERT_EQ(TheSheet().views.size(), 4U) << refusal;
    EXPECT_TRUE(Canvas().Graphics().pending);
    EXPECT_FALSE(progress->isHidden());
    button->click(); // Continue
    EXPECT_TRUE(QTest::qWaitFor([&]() { return !Canvas().Graphics().pending; }, 60000));
    EXPECT_TRUE(QTest::qWaitFor([&]() { return progress->isHidden(); }, 60000));
}

TEST_F(DesktopDrawingTest, AnExplodedViewIsDrawn) {
    AddBox(60, 40, 20, {0, 0, 20});
    const auto heightOf = [this](std::size_t view) {
        const auto geometry = Canvas().CurrentModel().Geometry(TheSheet(), TheSheet().views[view]);
        EXPECT_TRUE(geometry->error.empty()) << geometry->error;
        return geometry->high.v - geometry->low.v;
    };
    AddFourViews({{"arrangement", 1}});
    ASSERT_EQ(TheSheet().views.size(), 4U) << refusal;
    EXPECT_GT(heightOf(0), 41.0);
    EXPECT_GT(heightOf(2), 41.0) << "The side view comes from the first one";
    Edit(TheSheet().views[0].id, {{"arrangement", 0}});
    EXPECT_DOUBLE_EQ(heightOf(0), 40.0);
    EXPECT_DOUBLE_EQ(heightOf(2), 40.0);
}

TEST_F(DesktopDrawingTest, AViewShowsTheCheckedBodies) {
    AddBox(10, 40, 20, {100, 0, 0});
    AddBox(15, 40, 20, {200, 0, 0});
    const auto widthOf = [this](std::size_t view) {
        const auto geometry = Canvas().CurrentModel().Geometry(TheSheet(), TheSheet().views.at(view));
        EXPECT_EQ(geometry->error, "");
        return geometry->high.u - geometry->low.u;
    };
    const auto second = session.ListBodies()[1].id;
    const auto third = session.ListBodies()[2].id;
    const auto nameOf = [](QDialog& panel, int row) { return panel.findChild<QListWidget*>(QStringLiteral("bodyList"))->item(row)->text(); };
    ClickAndUse(QStringLiteral("baseViewsButton"), [&](QDialog& panel) {
        auto* list = panel.findChild<QListWidget*>(QStringLiteral("bodyList"));
        EXPECT_FALSE(list->isVisibleTo(&panel));
        panel.findChild<QComboBox*>(QStringLiteral("bodies"))->setCurrentIndex(1);
        EXPECT_TRUE(list->isVisibleTo(&panel));
        ASSERT_EQ(list->count(), 3);
        panel.findChild<QLineEdit*>(QStringLiteral("findBody"))->setText(nameOf(panel, 1));
        EXPECT_TRUE(list->item(0)->isHidden());
        EXPECT_FALSE(list->item(1)->isHidden());
        panel.findChild<QPushButton*>(QStringLiteral("checkBodies"))->click();
        EXPECT_EQ(list->item(0)->checkState(), Qt::Unchecked);
        ClickBeside(0, 90);
        Accept(panel);
    });
    ASSERT_EQ(TheSheet().views.size(), 2U) << refusal;
    EXPECT_EQ(TheSheet().views[0].bodies, std::vector<std::string>{second});
    EXPECT_NEAR(widthOf(0), 10.0, 1.0e-6);
    EXPECT_NEAR(widthOf(1), 10.0, 1.0e-6);

    Click(QStringLiteral("partsListButton"));
    ASSERT_EQ(TheSheet().tables.size(), 1U);
    EXPECT_EQ(TheSheet().tables[0].view, TheSheet().views[0].id);

    // The panel of the view opens with them, and changes them.
    WithPanel([&]() { emit Canvas().EditRequested(TheSheet().views[0].id); }, [&](QDialog& panel) {
        auto* list = panel.findChild<QListWidget*>(QStringLiteral("bodyList"));
        EXPECT_EQ(panel.findChild<QComboBox*>(QStringLiteral("bodies"))->currentIndex(), 1);
        EXPECT_EQ(list->item(1)->checkState(), Qt::Checked);
        list->item(1)->setCheckState(Qt::Unchecked);
        list->item(2)->setCheckState(Qt::Checked);
        Accept(panel);
    });
    EXPECT_EQ(TheSheet().views[0].bodies, std::vector<std::string>{third});
    EXPECT_NEAR(widthOf(1), 15.0, 1.0e-6);
    Edit(TheSheet().views[0].id, {{"bodies", 0}});
    EXPECT_TRUE(TheSheet().views[0].bodies.empty());
    EXPECT_NEAR(widthOf(0), 215.0, 1.0e-6);
}

TEST_F(DesktopDrawingTest, AViewOfNoBodyIsRefused) {
    AddBox(10, 40, 20, {100, 0, 0});
    ClickAndUse(QStringLiteral("baseViewsButton"), [&](QDialog& panel) { Accept(panel, {{"bodies", 1}}); });
    EXPECT_NE(refusal.find("at least one body"), std::string::npos) << refusal;
    EXPECT_TRUE(TheSheet().views.empty());
}

TEST_F(DesktopDrawingTest, CancellingBaseViewLeavesTheSheetEmpty) {
    ClickAndUse(QStringLiteral("baseViewsButton"), [&](QDialog& panel) {
        EXPECT_FALSE(Canvas().Graphics().strokes.empty());
        panel.reject();
    });
    EXPECT_TRUE(TheSheet().views.empty());
}

TEST_F(DesktopDrawingTest, WrongScaleIsRefused) {
    ClickAndUse(QStringLiteral("baseViewsButton"), [&](QDialog& panel) {
        panel.findChild<QComboBox*>(QStringLiteral("scale"))->setCurrentText(QStringLiteral("half"));
        Accept(panel);
    });
    EXPECT_NE(refusal.find("1:2"), std::string::npos) << refusal;
    EXPECT_TRUE(TheSheet().views.empty());
}

TEST_F(DesktopDrawingTest, ProjectedViewsAreClickedIntoPlace) {
    const int top = AddTopView();
    Click(QStringLiteral("projectedViewButton"));
    ClickAt(At(top, 30, 20));
    ClickAt(At(top, 32, -60));
    ClickAt(At(top, 130, 90));
    QTest::keyClick(&Canvas(), Qt::Key_Escape);
    ASSERT_EQ(TheSheet().views.size(), 3U) << status;
    const View& front = TheSheet().views[1];
    EXPECT_NEAR(front.at.u, FindView(TheSheet(), top)->at.u, 1.0e-9);
    EXPECT_NEAR(front.frame.up.z, 1.0, 1.0e-9);
    EXPECT_TRUE(TheSheet().views[2].pictorial);
}

TEST_F(DesktopDrawingTest, SectionAndDetailAreClickedIntoPlace) {
    const int top = AddTopView();
    Click(QStringLiteral("drawingSectionButton"));
    ClickAt(At(top, 30, 20));
    ClickAt(At(top, -10, 20));
    ClickAt(At(top, 70, 20.5)); // Nearly level, so it becomes level
    ClickAt(At(top, 30, -60));
    ASSERT_EQ(TheSheet().views.size(), 2U) << status;
    const View& section = TheSheet().views.back();
    EXPECT_EQ(section.kind, ViewKind::Section);
    EXPECT_DOUBLE_EQ(section.cutFrom.v, section.cutTo.v);
    EXPECT_FALSE(Canvas().CurrentModel().Geometry(TheSheet(), section)->cuts.empty());

    Click(QStringLiteral("detailViewButton"));
    ClickAt(At(top, 60, 40));
    ClickAt(At(top, 70, 40));
    ClickAt(At(top, 120, 60));
    ASSERT_EQ(TheSheet().views.size(), 3U) << status;
    EXPECT_NEAR(TheSheet().views.back().detailRadius, 10.0, 0.5);
    EXPECT_DOUBLE_EQ(TheSheet().views.back().scale, 2.0);
    EXPECT_EQ(TheSheet().views.back().name, "B");
}

TEST_F(DesktopDrawingTest, AuxiliaryViewLooksAtTheEdge) {
    const int top = AddTopView();
    Click(QStringLiteral("auxiliaryViewButton"));
    ClickAt(At(top, 60, 25));
    ClickAt(At(top, 120, 20));
    ASSERT_EQ(TheSheet().views.size(), 2U) << status;
    EXPECT_NEAR(TheSheet().views.back().direction.u, 1.0, 1.0e-9);
}

TEST_F(DesktopDrawingTest, DimensionFollowsTheModel) {
    const int top = AddTopView();
    Click(QStringLiteral("drawingDimensionButton"));
    ClickAt(At(top, 30, 0));
    ClickAt(At(top, 30, -14));
    ASSERT_EQ(TheSheet().dimensions.size(), 1U) << status;
    const int id = TheSheet().dimensions[0].id;
    EXPECT_EQ(TheSheet().dimensions[0].kind, DimensionKind::Horizontal);
    const auto shows = [&](const std::string& text) {
        const auto& labels = Canvas().Graphics().labels;
        return std::any_of(labels.begin(), labels.end(), [&](const auto& l) { return l.owner == id && l.text == text; });
    };
    EXPECT_TRUE(shows("60"));

    auto box = *session.GetFeature(session.ListFeatures()[0].id);
    box.parameters["dx"] = 75;
    ASSERT_TRUE(session.UpdateFeature(box).ok);
    workspace.RefreshFromDocument();
    EXPECT_TRUE(shows("75"));

    Edit(id, {{"tolerance", 1}, {"upper", 0.2}});
    EXPECT_TRUE(shows("75 ±0.2"));
    Edit(id, {{"tolerance", 2}, {"upper", -1}, {"lower", 1}});
    EXPECT_NE(refusal.find("upper"), std::string::npos) << refusal;
}

TEST_F(DesktopDrawingTest, DraggingMovesAndUndoBringsBack) {
    const int top = AddTopView();
    const Vec2 before = FindView(TheSheet(), top)->at;
    Drag(At(top, 30, 20), At(top, 60, 45));
    const Vec2 after = FindView(TheSheet(), top)->at;
    EXPECT_NEAR(after.u - before.u, 30.0, 0.5);
    EXPECT_NEAR(after.v - before.v, 25.0, 0.5);
    Run("edit.undo");
    EXPECT_DOUBLE_EQ(FindView(TheSheet(), top)->at.u, before.u);
    EXPECT_EQ(session.ListFeatures().size(), 1U) << "Undo works on the drawing, not on the model";
    Run("edit.redo");
    EXPECT_DOUBLE_EQ(FindView(TheSheet(), top)->at.u, after.u);
    ClickAt(At(top, 30, 20));
    QTest::keyClick(&Canvas(), Qt::Key_Delete);
    EXPECT_TRUE(TheSheet().views.empty());
}

TEST_F(DesktopDrawingTest, NotesAreWritten) {
    const int top = AddTopView();
    Click(QStringLiteral("leaderTextButton"));
    ClickAt(At(top, 60, 40));
    WithPanel([&]() { ClickAt(At(top, 80, 60)); }, [&](QDialog& panel) {
        EXPECT_EQ(panel.focusWidget(), panel.findChild<QPlainTextEdit*>(QStringLiteral("text")));
        panel.findChild<QPlainTextEdit*>(QStringLiteral("text"))->setPlainText(QStringLiteral("Sharp\nedge"));
        Accept(panel); });
    ASSERT_EQ(TheSheet().notes.size(), 1U) << refusal;
    EXPECT_EQ(TheSheet().notes[0].text, "Sharp\nedge");
    ASSERT_TRUE(TheSheet().notes[0].tip.has_value());
    EXPECT_NEAR(TheSheet().notes[0].tip->u, 60.0, 1.0e-6) << "The tip snaps to the corner";

    Click(QStringLiteral("drawingTextButton"));
    WithPanel([&]() { ClickAt({50, 80}); }, [&](QDialog& panel) { Accept(panel); });
    EXPECT_FALSE(refusal.empty()) << "An empty text is refused";
    EXPECT_EQ(TheSheet().notes.size(), 1U);
}

/// Without a drawing. The Environments tab starts one.
class NewDrawingTest : public DesktopWorkspaceTest {
protected:
    NewDrawingTest() {
        workspace.resize(1400, 900);
        AddBox(60, 40, 20);
    }

    /// Clicks Drawing, and hands the window that opens to `use`. False when none opens.
    bool OpenDrawingTab(const std::function<void(QDialog&)>& use) {
        bool asked = false;
        QTimer::singleShot(50, &workspace, [&]() {
            if (auto* ask = workspace.findChild<QDialog*>(QStringLiteral("newDocumentDialog"))) {
                asked = true;
                use(*ask);
            }
        });
        Click(QStringLiteral("openDrawingButton"));
        QTest::qWait(120);
        return asked;
    }
    [[nodiscard]] DrawingCanvas* SheetOnScreen() { return workspace.findChild<DrawingCanvas*>(QStringLiteral("drawingCanvas")); }
    [[nodiscard]] bool SheetIsShown() { return SheetOnScreen() != nullptr && SheetOnScreen()->isVisibleTo(&workspace); }
    const Sheet& TheSheet() { return SheetOnScreen()->CurrentSheet(); }
};

TEST_F(NewDrawingTest, StartsWithTheChosenPaper) {
    EXPECT_TRUE(OpenDrawingTab([](QDialog& ask) { ask.reject(); }));
    EXPECT_FALSE(SheetIsShown()) << "back to the tab before";
    EXPECT_TRUE(OpenDrawingTab([](QDialog& ask) {
        ask.findChild<QAbstractButton*>(QStringLiteral("inch"))->setChecked(true);
        EXPECT_EQ(ask.findChild<QAbstractButton*>(QStringLiteral("paperA3")), nullptr);
        ask.findChild<QAbstractButton*>(QStringLiteral("paperANSIC"))->setChecked(true);
        ask.findChild<QAbstractButton*>(QStringLiteral("portrait"))->setChecked(true);
        ask.accept();
    }));
    ASSERT_TRUE(SheetIsShown());
    EXPECT_DOUBLE_EQ(TheSheet().width, 431.8);
    EXPECT_DOUBLE_EQ(TheSheet().height, 558.8);
    EXPECT_EQ(workspace.Unit(), spark3d::document::LengthUnit::Millimeter) << "the unit is that of the model";
    EXPECT_TRUE(TheSheet().views.empty());
    // Asked once.
    workspace.findChild<QTabWidget*>(QStringLiteral("InventorRibbon"))->setCurrentIndex(0);
    EXPECT_FALSE(OpenDrawingTab([](QDialog& ask) { ask.reject(); }));
    EXPECT_TRUE(SheetIsShown());
}

TEST_F(DesktopDrawingTest, SheetSetupChangesPaperProjectionAndTitleBlock) {
    AddTopView();
    ClickAndUse(QStringLiteral("sheetSetupButton"), [&](QDialog& panel) {
        EXPECT_TRUE(panel.findChild<QLineEdit*>(QStringLiteral("author"))->text().isEmpty());
        EXPECT_TRUE(panel.findChild<QLineEdit*>(QStringLiteral("author"))->placeholderText().isEmpty());
        panel.findChild<QLineEdit*>(QStringLiteral("title"))->setText(QStringLiteral("Cover plate"));
        Accept(panel, {{"sheetSize", 0}, {"projection", 1}});
    });
    EXPECT_DOUBLE_EQ(TheSheet().width, 297.0);
    const auto& labels = Canvas().Graphics().labels;
    EXPECT_TRUE(std::any_of(labels.begin(), labels.end(), [](const auto& l) { return l.text == "Cover plate"; }));
    Click(QStringLiteral("newSheetButton"));
    auto* tabs = workspace.findChild<QTabBar*>(QStringLiteral("sheetTabs"));
    EXPECT_EQ(tabs->count(), 2);
    EXPECT_EQ(tabs->currentIndex(), 1);
    EXPECT_TRUE(TheSheet().views.empty());
    tabs->setCurrentIndex(0);
    EXPECT_EQ(TheSheet().views.size(), 1U);
}

TEST_F(DesktopDrawingTest, SheetSetupChoosesTheStandardOfTheDimensions) {
    AddTopView();
    const auto isShown = [&](const std::string& text) {
        const auto& labels = Canvas().Graphics().labels;
        return std::any_of(labels.begin(), labels.end(), [&](const auto& each) { return each.text.find(text) != std::string::npos; });
    };
    EXPECT_TRUE(isShown("ASME Y14.5-2018"));
    ClickAndUse(QStringLiteral("sheetSetupButton"), [&](QDialog& panel) {
        panel.findChild<QLineEdit*>(QStringLiteral("tolerances"))->setText(QStringLiteral("X.X \u00b10.2; ANGLES \u00b11\u00b0"));
        Accept(panel, {{"standard", 0}});
    });
    EXPECT_TRUE(isShown("X.X \u00b10.2"));
    ClickAndAccept(QStringLiteral("sheetSetupButton"), {{"standard", 1}});
    EXPECT_FALSE(isShown("ASME"));
}

TEST_F(DesktopDrawingTest, ModelCommandsBringTheModelBack) {
    EXPECT_TRUE(Canvas().isVisibleTo(&workspace));
    QTimer::singleShot(0, [&]() {
        if (auto* panel = OpenDialog()) {
            panel->reject();
        }
    });
    Run("model.hole");
    EXPECT_FALSE(Canvas().isVisibleTo(&workspace));
    OpenTab(QStringLiteral("Drawing"));
    EXPECT_TRUE(Canvas().isVisibleTo(&workspace));
    OpenTab(QStringLiteral("View"));
    EXPECT_FALSE(Canvas().isVisibleTo(&workspace));
}

TEST_F(DesktopDrawingTest, TheRibbonHasTheTabsOfADrawing) {
    auto* ribbon = workspace.findChild<QTabWidget*>(QStringLiteral("InventorRibbon"));
    const auto shown = [ribbon](const QString& name) {
        int count = 0;
        for (int i = 0; i < ribbon->count(); ++i) {
            count += ribbon->isTabVisible(i) && ribbon->tabText(i) == name ? 1 : 0;
        }
        return count;
    };
    EXPECT_EQ(shown(QStringLiteral("Place Views")), 1);
    EXPECT_EQ(shown(QStringLiteral("Annotate")), 1);
    // A tool of the second tab leaves that tab open.
    OpenTab(QStringLiteral("View"));
    EXPECT_EQ(shown(QStringLiteral("Drawing")), 1);
    EXPECT_EQ(shown(QStringLiteral("Annotate")), 1) << "the one for the model";
    OpenTab(QStringLiteral("Drawing"));
    for (int i = 0; i < ribbon->count(); ++i) {
        if (ribbon->isTabVisible(i) && ribbon->tabText(i) == QStringLiteral("Annotate")) {
            ribbon->setCurrentIndex(i);
        }
    }
    EXPECT_TRUE(Canvas().isVisibleTo(&workspace));
    Click(QStringLiteral("drawingTextButton"));
    EXPECT_EQ(ribbon->tabText(ribbon->currentIndex()), QStringLiteral("Annotate"));
    EXPECT_EQ(Canvas().CurrentTool(), DrawingCanvas::Tool::Text);
}

TEST_F(DesktopDrawingTest, TheBrowserListsSheetsAndViews) {
    AddFourViews();
    auto* browser = workspace.findChild<QTreeWidget*>(QStringLiteral("drawingBrowser"));
    ASSERT_TRUE(browser->isVisibleTo(&workspace));
    EXPECT_FALSE(workspace.findChild<QTreeWidget*>(QStringLiteral("modelBrowser"))->isVisibleTo(&workspace));
    auto* root = browser->topLevelItem(0);
    ASSERT_EQ(root->childCount(), 1);
    auto* first = root->child(0);
    ASSERT_EQ(first->childCount(), 2) << "the title block and the base view";
    auto* base = first->child(1);
    EXPECT_EQ(base->text(0), QStringLiteral("View 1: Base"));
    ASSERT_EQ(base->childCount(), 3);
    EXPECT_EQ(base->child(0)->text(0), QStringLiteral("View 2: Projected"));
    EXPECT_EQ(base->child(2)->text(0), QStringLiteral("View 4: Isometric"));

    emit browser->itemClicked(base->child(0), 0);
    QCoreApplication::processEvents();
    EXPECT_EQ(Canvas().Selected(), TheSheet().views[1].id);
    EXPECT_EQ(browser->currentItem()->text(0), QStringLiteral("View 2: Projected"));

    Click(QStringLiteral("newSheetButton"));
    root = browser->topLevelItem(0);
    ASSERT_EQ(root->childCount(), 2);
    EXPECT_TRUE(root->child(1)->font(0).bold());
    emit browser->itemDoubleClicked(root->child(0), 0);
    QCoreApplication::processEvents();
    EXPECT_EQ(Canvas().SheetIndex(), 0);
    EXPECT_TRUE(browser->topLevelItem(0)->child(0)->font(0).bold());

    OpenTab(QStringLiteral("View"));
    EXPECT_FALSE(browser->isVisibleTo(&workspace));
}

TEST_F(DesktopDrawingTest, DrawingIsSavedInTheDocument) {
    const int top = AddTopView();
    PickFile(folder.filePath(QStringLiteral("plate.SPARK")));
    Run("file.save");
    EXPECT_FALSE(workspace.IsModified()) << status;
    Drag(At(top, 30, 20), At(top, 50, 20));
    EXPECT_TRUE(workspace.IsModified());
    EXPECT_EQ(title, "plate *");
    Answer(QMessageBox::Discard); // An open document would be shown as it is, and not as it was saved.
    Run("file.close");
    OpenTab(QStringLiteral("Drawing"));
    EXPECT_TRUE(TheSheet().views.empty());
    EXPECT_FALSE(workspace.IsModified());
    ASSERT_TRUE(workspace.OpenFile(folder.filePath(QStringLiteral("plate.SPARK")))) << status;
    ASSERT_EQ(TheSheet().views.size(), 1U);
    EXPECT_FALSE(workspace.IsModified());
}

TEST_F(DesktopDrawingTest, ExportsTheSheets) {
    AddTopView();
    Click(QStringLiteral("newSheetButton"));
    const QByteArray pdf = Export(QStringLiteral("exportDrawingButton"), QStringLiteral("two.pdf"));
    EXPECT_TRUE(pdf.startsWith("%PDF"));
    EXPECT_TRUE(pdf.contains("/Count 2")) << "One page for each sheet";
    // The page has the size of the paper: A3 is 420 x 297 mm, or 1190.6 x 841.9 points.
    const auto box = pdf.mid(pdf.indexOf("/MediaBox"), 60).replace('[', ' ').replace(']', ' ').simplified().split(' ');
    ASSERT_GE(box.size(), 5);
    EXPECT_NEAR(box[3].toDouble(), 1190.6, 1.0);
    EXPECT_NEAR(box[4].toDouble(), 841.9, 1.0);
    EXPECT_TRUE(!pdf.contains("/Author") || pdf.contains("/Author ()")) << "No name goes into the file by itself";
    workspace.findChild<QTabBar*>(QStringLiteral("sheetTabs"))->setCurrentIndex(0);
    const QByteArray dxf = Export(QStringLiteral("exportDrawingDxfButton"), QStringLiteral("one.dxf"));
    EXPECT_TRUE(dxf.contains("AC1009"));
    EXPECT_TRUE(dxf.contains("VISIBLE"));
}

TEST_F(DesktopDrawingTest, ExportsDwg) {
    AddTopView();
    workspace.SetDwgProgram("no-such-program");
    Click(QStringLiteral("exportDrawingDwgButton"));
    EXPECT_NE(status.find("DXF"), std::string::npos) << status;
#ifdef SPARK3D_DWG_PROGRAM
    workspace.SetDwgProgram(SPARK3D_DWG_PROGRAM);
    const QByteArray dwg = Export(QStringLiteral("exportDrawingDwgButton"), QStringLiteral("one.dwg"));
    EXPECT_TRUE(dwg.startsWith("AC1015")) << status;
    EXPECT_GT(dwg.size(), 5000);
#endif
}

TEST_F(DesktopDrawingTest, DeleteRemovesTheViewChosenInTheBrowser) {
    AddFourViews();
    auto* browser = workspace.findChild<QTreeWidget*>(QStringLiteral("drawingBrowser"));
    emit browser->itemClicked(browser->topLevelItem(0)->child(0)->child(1)->child(2), 0);
    QCoreApplication::processEvents();
    auto* remove = browser->findChild<QShortcut*>();
    ASSERT_NE(remove, nullptr);
    EXPECT_EQ(remove->key(), QKeySequence(Qt::Key_Delete));
    emit remove->activated();
    EXPECT_EQ(TheSheet().views.size(), 3U);
}

TEST_F(DesktopDrawingTest, UndoGoesOnWithTheDimensionTool) {
    const int top = AddTopView();
    Canvas().Edit(QStringLiteral("Move"), [top](auto&, auto& sheet) { spark3d::drawing::MoveView(sheet, top, {5, 0}); });
    Canvas().SetTool(DrawingCanvas::Tool::Dimension);
    Run("edit.undo");
    EXPECT_EQ(Canvas().CurrentTool(), DrawingCanvas::Tool::Dimension);
    Run("edit.redo");
    Canvas().SetTool(DrawingCanvas::Tool::Text);
    Run("edit.undo");
    EXPECT_EQ(Canvas().CurrentTool(), DrawingCanvas::Tool::Select);
}

TEST_F(DesktopDrawingTest, ANewSheetIsShownAsAWhole) {
    Canvas().FitAll();
    const auto corner = Canvas().ToScreen({0, 0});
    Canvas().PanBy({5000.0, 0.0});
    Click(QStringLiteral("newSheetButton"));
    EXPECT_NEAR(Canvas().ToScreen({0, 0}).x(), corner.x(), 1.0);
}

TEST_F(DesktopDrawingTest, ATextStartsInItsTextBox) {
    Click(QStringLiteral("drawingTextButton"));
    WithPanel([&]() { ClickAt({50, 80}); }, [&](QDialog& panel) {
        EXPECT_EQ(panel.focusWidget(), panel.findChild<QPlainTextEdit*>(QStringLiteral("text")));
        panel.reject(); });
}

TEST_F(DesktopDrawingTest, BreakShortensTheViewAndComesOffAgain) {
    const int top = AddTopView();
    Click(QStringLiteral("breakViewButton"));
    ClickAt(At(top, 30, 20));
    ClickAt(At(top, 20, 20));
    ClickAt(At(top, 22, 20));
    EXPECT_NE(status.find("short"), std::string::npos) << status;
    ClickAt(At(top, 45, 21));
    ASSERT_EQ(TheSheet().views[0].breaks.size(), 1U) << status;
    EXPECT_TRUE(TheSheet().views[0].breaks[0].upright);
    EXPECT_NEAR(At(top, 60, 0).u - At(top, 0, 0).u, 60.0 - 25.0 + spark3d::drawing::kBreakGap, 0.6);
    Edit(top, {{"breaks", 0}});
    EXPECT_TRUE(TheSheet().views[0].breaks.empty());
    Run("edit.undo");
    EXPECT_EQ(TheSheet().views[0].breaks.size(), 1U);
}

TEST_F(DesktopDrawingTest, SymbolsAreClickedIntoPlaceAndEdited) {
    const int top = AddTopView();
    const auto place = [&](const char* button, double u, const std::map<QString, double>& values, const std::map<QString, QString>& texts) {
        Click(QString::fromLatin1(button));
        ClickAt(At(top, u, 40));
        WithPanel([&]() { ClickAt(At(top, u + 5, 60)); }, [&](QDialog& panel) {
            for (const auto& [name, text] : texts) {
                panel.findChild<QLineEdit*>(name)->setText(text);
            }
            Accept(panel, values); });
    };
    place("surfaceTextureButton", 10, {{"process", 2}}, {{"value", "Rz 6.3"}});
    place("geometricToleranceButton", 20, {{"characteristic", 7}, {"diameter", 0}}, {{"value", "0.05"}, {"datum1", "B"}});
    place("weldSymbolButton", 40, {{"weld", 2}, {"side", 2}, {"allAround", 1}}, {{"size", "6"}});
    ASSERT_EQ(TheSheet().symbols.size(), 3U) << refusal;
    EXPECT_NEAR(TheSheet().symbols[0].tip.u, 10.0, 0.5) << "The arrow points at the clicked place of the edge";
    EXPECT_NEAR(TheSheet().symbols[0].tip.v, 40.0, 1.0e-6);
    const auto& tolerance = std::get<spark3d::drawing::GeometricTolerance>(TheSheet().symbols[1].sign);
    EXPECT_EQ(tolerance.characteristic, spark3d::drawing::Characteristic::Perpendicularity);
    EXPECT_FALSE(tolerance.diameter);
    EXPECT_EQ(tolerance.datums, std::vector<std::string>{"B"});
    EXPECT_TRUE(std::get<spark3d::drawing::Weld>(TheSheet().symbols[2].sign).allAround);

    WithPanel([&]() { emit Canvas().EditRequested(TheSheet().symbols[1].id); }, [&](QDialog& panel) {
        panel.findChild<QLineEdit*>(QStringLiteral("value"))->clear();
        Accept(panel); });
    EXPECT_FALSE(refusal.empty()) << "A frame without a value is refused";
    EXPECT_EQ(std::get<spark3d::drawing::GeometricTolerance>(TheSheet().symbols[1].sign).value, "0.05");

    // Dragging the sign leaves the tip where it is.
    const auto old = TheSheet().symbols[1];
    Drag({old.at.u + 3.5, old.at.v + 3.5}, {old.at.u + 23.5, old.at.v + 3.5});
    EXPECT_NEAR(TheSheet().symbols[1].at.u, old.at.u + 20.0, 0.5);
    EXPECT_DOUBLE_EQ(TheSheet().symbols[1].tip.u, old.tip.u);
}

TEST_F(DesktopDrawingTest, BalloonsAndDatumsGoOnUntilEscape) {
    const int top = AddTopView();
    Click(QStringLiteral("balloonButton"));
    ClickAt(At(top, 10, 40));
    ClickAt(At(top, 10, 60));
    ClickAt(At(top, 60, 10));
    ClickAt(At(top, 80, 10));
    QTest::keyClick(&Canvas(), Qt::Key_Escape);
    ASSERT_EQ(TheSheet().symbols.size(), 2U) << status;
    const auto& labels = Canvas().Graphics().labels;
    EXPECT_TRUE(std::any_of(labels.begin(), labels.end(), [&](const auto& l) { return l.owner == TheSheet().symbols[0].id && l.text == "1"; }));
    Click(QStringLiteral("datumButton"));
    ClickAt(At(top, 0, 10));
    ClickAt(At(top, -20, 10));
    ClickAt(At(top, 30, 0));
    ClickAt(At(top, 30, -20));
    QTest::keyClick(&Canvas(), Qt::Key_Escape);
    ASSERT_EQ(TheSheet().symbols.size(), 4U) << status;
    EXPECT_EQ(std::get<spark3d::drawing::Datum>(TheSheet().symbols[3].sign).letter, "B");
}

TEST_F(DesktopDrawingTest, TablesFollowTheModel) {
    const int top = AddTopView();
    Click(QStringLiteral("holeTableButton"));
    ClickAt(At(top, 30, 20));
    EXPECT_NE(status.find("no round holes"), std::string::npos) << status;
    QTest::keyClick(&Canvas(), Qt::Key_Escape);

    FeatureNode hole;
    hole.type = FeatureType::Hole;
    hole.targetBodyId = session.ListBodies()[0].id;
    hole.targetFaceId = Face(hole.targetBodyId, up);
    hole.parameters = {{"diameter", 8}, {"throughAll", 1}};
    ASSERT_TRUE(session.AddFeature(hole).ok);
    workspace.RefreshFromDocument();
    Click(QStringLiteral("holeTableButton"));
    ClickAt(At(top, 10, 10));
    ClickAt(At(top, 0.5, 0.5)); // Snaps to the corner
    ClickAt({30, 280});
    ASSERT_EQ(TheSheet().tables.size(), 1U) << status;
    const auto shows = [&](const std::string& text) {
        const auto& labels = Canvas().Graphics().labels;
        return std::any_of(labels.begin(), labels.end(), [&](const auto& l) { return l.text == text; });
    };
    EXPECT_TRUE(shows("Ø8 THRU"));
    EXPECT_TRUE(shows("30"));

    Click(QStringLiteral("partsListButton"));
    ASSERT_EQ(TheSheet().tables.size(), 2U);
    EXPECT_TRUE(shows("SPK-" + session.ListBodies()[0].id));
    Click(QStringLiteral("partsListButton"));
    EXPECT_EQ(TheSheet().tables.size(), 2U) << "One is enough";
    AddBox(5, 5, 5, {100, 0, 0});
    EXPECT_TRUE(shows("SPK-" + session.ListBodies()[1].id));

    // The whole table is a handle, not only its lines.
    const auto list = TheSheet().tables[1];
    Drag({list.at.u - 3, list.at.v + 2}, {list.at.u - 43, list.at.v + 12});
    EXPECT_NEAR(TheSheet().tables[1].at.u, list.at.u - 40, 0.5);
}

TEST(DrawnDocument, AFastenerIsOrderedByItsName) {
    spark3d::document::BomLine line;
    line.name = "Hex bolt M16 x 55";
    line.bodies = {"body_3"};
    EXPECT_EQ(spark3d::ui::sheets::PartNumberOf(line), QStringLiteral("SPK-body_3"));
    line.isFastener = true;
    EXPECT_EQ(spark3d::ui::sheets::PartNumberOf(line), QStringLiteral("Hex bolt M16 x 55"));
    line.partNumber = "B-100";
    EXPECT_EQ(spark3d::ui::sheets::PartNumberOf(line), QStringLiteral("B-100"));
}

TEST_F(DesktopDrawingTest, RevisionsAreAddedChangedAndRemoved) {
    const auto revise = [&](const QString& description, const std::map<QString, double>& values) {
        ClickAndUse(QStringLiteral("revisionTableButton"), [&](QDialog& panel) {
            for (const auto& [name, value] : values) {
                if (name == QLatin1String("entry")) {
                    panel.findChild<QComboBox*>(name)->setCurrentIndex(static_cast<int>(value));
                }
            }
            if (!description.isEmpty()) {
                panel.findChild<QLineEdit*>(QStringLiteral("description"))->setText(description);
            }
            Accept(panel, values);
        });
    };
    revise(QStringLiteral("First issue"), {});
    revise(QStringLiteral("Larger hole"), {});
    ASSERT_EQ(TheSheet().tables.size(), 1U);
    const auto& revisions = TheSheet().tables[0].revisions;
    ASSERT_EQ(revisions.size(), 2U);
    EXPECT_EQ(revisions[0].name, "A");
    EXPECT_EQ(revisions[1].name, "B");
    EXPECT_FALSE(revisions[1].date.empty());
    revise(QStringLiteral("Much larger hole"), {{"entry", 2}});
    EXPECT_EQ(TheSheet().tables[0].revisions[1].description, "Much larger hole");
    revise({}, {{"entry", 1}, {"remove", 1}});
    ASSERT_EQ(TheSheet().tables[0].revisions.size(), 1U);
    EXPECT_EQ(TheSheet().tables[0].revisions[0].name, "B");
}

TEST_F(DesktopDrawingTest, TemplateStartsNewDrawings) {
    ClickAndAccept(QStringLiteral("sheetSetupButton"), {{"sheetSize", 0}, {"paperOrientation", 1}, {"projection", 1}});
    const double width = TheSheet().width;
    ASSERT_NE(width, 420.0);
    const QString file = folder.filePath(QStringLiteral("shop.spark3dsheet"));
    ClickAndUse(QStringLiteral("saveTemplateButton"), [&](QDialog& panel) {
        PickFile(file);
        Accept(panel, {{"start", 1}});
    });
    ASSERT_TRUE(QFile::exists(file)) << status << Error();

    workspace.MarkSaved();
    Run("file.new");
    OpenTab(QStringLiteral("Drawing"));
    EXPECT_DOUBLE_EQ(TheSheet().width, width);
    EXPECT_FALSE(workspace.IsModified()) << "nobody has drawn anything yet";

    // The standard sheet is for new drawings again.
    ClickAndAccept(QStringLiteral("openTemplateButton"), {{"template", 1}, {"start", 1}});
    EXPECT_DOUBLE_EQ(TheSheet().width, 420.0);
    workspace.MarkSaved();
    Run("file.new");
    OpenTab(QStringLiteral("Drawing"));
    EXPECT_DOUBLE_EQ(TheSheet().width, 420.0);

    ClickAndUse(QStringLiteral("openTemplateButton"), [&](QDialog& panel) {
        PickFile(file);
        Accept(panel, {{"template", 0}});
    });
    EXPECT_DOUBLE_EQ(TheSheet().width, width) << Error();
}

TEST_F(DesktopDrawingTest, OwnTitleBlockAsksForItsFields) {
    const QString file = folder.filePath(QStringLiteral("block.dxf"));
    ClickAndUse(QStringLiteral("titleBlockButton"), [&](QDialog& panel) {
        PickFile(file);
        Accept(panel, {{"titleBlock", 2}});
    });
    QFile dxf(file);
    ASSERT_TRUE(dxf.open(QIODevice::ReadWrite)) << Error();
    QByteArray text = dxf.readAll();
    ASSERT_TRUE(text.contains("<REVISION>"));
    text.replace("<REVISION>", "<COMPANY>");
    dxf.resize(0);
    dxf.write(text);
    dxf.close();

    ClickAndUse(QStringLiteral("titleBlockButton"), [&](QDialog& panel) {
        PickFile(file);
        Accept(panel, {{"titleBlock", 0}});
    });
    ASSERT_NE(TheSheet().block, nullptr) << Error();
    const auto shows = [&](const std::string& wanted) {
        return std::any_of(Canvas().Graphics().labels.begin(), Canvas().Graphics().labels.end(), [&](const auto& each) { return each.text == wanted; });
    };
    ClickAndUse(QStringLiteral("sheetSetupButton"), [&](QDialog& panel) {
        auto* field = panel.findChild<QLineEdit*>(QStringLiteral("ownCOMPANY"));
        ASSERT_NE(field, nullptr);
        field->setText(QStringLiteral("Example Works"));
        Accept(panel);
    });
    EXPECT_TRUE(shows("Example Works"));
    // Opening the panel again keeps what was typed.
    ClickAndAccept(QStringLiteral("sheetSetupButton"));
    EXPECT_TRUE(shows("Example Works"));

    QFile broken(folder.filePath(QStringLiteral("broken.dxf")));
    ASSERT_TRUE(broken.open(QIODevice::WriteOnly));
    broken.write("nothing");
    broken.close();
    ClickAndUse(QStringLiteral("titleBlockButton"), [&](QDialog& panel) {
        PickFile(broken.fileName());
        Accept(panel, {{"titleBlock", 0}});
    });
    EXPECT_FALSE(Error().empty());
    EXPECT_NE(TheSheet().block, nullptr) << "the old one stays";
}

TEST_F(DesktopDrawingTest, EditSheetChangesOnlyOneSheet) {
    AddTopView();
    Click(QStringLiteral("newSheetButton"));
    AddTopView();
    auto* tabs = workspace.findChild<QTabBar*>(QStringLiteral("sheetTabs"));
    const auto edit = [&](const std::function<void(QDialog&)>& use) { WithPanel([&]() { emit tabs->tabBarDoubleClicked(tabs->currentIndex()); }, use); };
    edit([&](QDialog& panel) {
        EXPECT_FALSE(panel.findChild<QLineEdit*>(QStringLiteral("title"))->isVisibleTo(&panel)) << "that belongs to all sheets";
        EXPECT_TRUE(panel.findChild<QLineEdit*>(QStringLiteral("sheetRevision"))->isVisibleTo(&panel));
        panel.findChild<QLineEdit*>(QStringLiteral("sheetRevision"))->setText(QStringLiteral("K"));
        Accept(panel, {{"blockCorner", 3}, {"uncounted", 1}, {"unprinted", 1}});
    });
    EXPECT_EQ(TheSheet().corner, spark3d::drawing::BlockCorner::UpperLeft);
    EXPECT_EQ(TheSheet().revision, "K");
    EXPECT_FALSE(TheSheet().isCounted);
    EXPECT_FALSE(TheSheet().isPrinted);
    tabs->setCurrentIndex(0);
    EXPECT_EQ(TheSheet().corner, spark3d::drawing::BlockCorner::LowerRight);
    EXPECT_TRUE(TheSheet().isPrinted);
    tabs->setCurrentIndex(1);
    const auto* browser = workspace.findChild<QTreeWidget*>(QStringLiteral("drawingBrowser"));
    EXPECT_EQ(browser->topLevelItem(0)->child(1)->text(0), QStringLiteral("Sheet 2 (not printed)"));

    // The PDF file and the printer get the first sheet only.
    const auto pages = [&](const QString& name) { return Export(QStringLiteral("exportDrawingButton"), name).count("/Type /Page\n"); };
    EXPECT_EQ(pages(QStringLiteral("one.pdf")), 1) << status << Error();
    edit([&](QDialog& panel) { Accept(panel, {{"unprinted", 0}}); });
    EXPECT_EQ(pages(QStringLiteral("two.pdf")), 2) << status << Error();
    edit([&](QDialog& panel) { Accept(panel, {{"unprinted", 1}}); });
    tabs->setCurrentIndex(0);
    edit([&](QDialog& panel) { Accept(panel, {{"unprinted", 1}}); });
    EXPECT_TRUE(Error().empty());
    Click(QStringLiteral("exportDrawingButton"));
    EXPECT_FALSE(Error().empty()) << "nothing is left to write";
}

} // namespace
