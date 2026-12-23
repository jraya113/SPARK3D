// Several open documents, each with its own tab
#include "desktop_test_fixture.hpp"

#include "document_window.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QToolBar>

namespace {

class DesktopDocumentsTest : public DesktopWorkspaceTest {
protected:
    DesktopDocumentsTest() { workspace.SetRecoveryFolder(folder.filePath(QStringLiteral("recovery"))); }

    QStringList Tabs() const {
        QStringList out;
        const auto* bar = workspace.findChild<QToolBar*>(QStringLiteral("documentTabs"));
        for (auto* place : bar->actions()) { // Without the tabs that are about to be deleted
            const auto* button = qobject_cast<QToolButton*>(bar->widgetForAction(place));
            if (button != nullptr && button->isCheckable() && button->objectName() != QLatin1String("homeTab")) {
                out << button->text() + (button->isChecked() ? QStringLiteral(" <") : QString());
            }
        }
        return out;
    }

    void ClickTab(const QString& text) {
        for (auto* button : workspace.findChildren<QToolButton*>(QStringLiteral("otherDocumentTab"))) {
            if (button->text() == text) {
                button->click();
                return;
            }
        }
        ADD_FAILURE() << "no tab " << text.toStdString() << " in " << Tabs().join(QLatin1Char('|')).toStdString();
    }

    void Save(const QString& name) {
        PickFile(folder.filePath(name));
        Run("file.save_as");
    }
};

} // namespace

TEST_F(DesktopDocumentsTest, ANewDocumentLeavesTheOthersOpen) {
    const auto body = AddBox(10, 20, 30);
    EXPECT_EQ(Tabs(), QStringList{"Part1 * <"});
    Run("file.new");
    EXPECT_EQ(Tabs(), (QStringList{"Part1 *", "Part2 <"}));
    EXPECT_TRUE(session.ListBodies().empty());
    EXPECT_FALSE(session.CanUndo());
    EXPECT_FALSE(workspace.IsModified());
    EXPECT_EQ(title, "Part2");

    AddBox(5, 5, 5);
    ClickTab(QStringLiteral("Part1 *"));
    EXPECT_EQ(Tabs(), (QStringList{"Part1 * <", "Part2 *"}));
    EXPECT_NEAR(Volume(body), 6000.0, 1e-6);
    EXPECT_TRUE(workspace.IsModified());
    Run("edit.undo"); // The steps stay with their document.
    EXPECT_TRUE(session.ListBodies().empty());
    EXPECT_FALSE(workspace.IsModified());
    Run("edit.redo");
    ClickTab(QStringLiteral("Part2 *"));
    EXPECT_NEAR(session.ListBodies().at(0).volume, 125.0, 1e-6);
}

TEST_F(DesktopDocumentsTest, NewAndOpenedDocumentsNeverReplaceAnother) {
    Run("file.new"); // Also not an empty one
    EXPECT_EQ(Tabs().size(), 2);
    Run("file.close");
    AddBox(10, 10, 10);
    Save(QStringLiteral("first.spark3d"));
    Run("file.new");
    ASSERT_TRUE(workspace.OpenInTab(folder.filePath(QStringLiteral("first.spark3d")))) << status; // It is open already.
    EXPECT_EQ(Tabs().size(), 2);
    EXPECT_EQ(title, "first");
    EXPECT_NE(status.find("already open"), std::string::npos) << status;
}

TEST_F(DesktopDocumentsTest, EveryDocumentKeepsItsSettings) {
    auto* material = workspace.findChild<QComboBox*>(QStringLiteral("materialChoice"));
    auto* finish = workspace.findChild<QComboBox*>(QStringLiteral("appearanceChoice"));
    AddBox(10, 10, 10);
    material->setCurrentIndex(material->findText(QStringLiteral("Polycarbonate")));
    finish->setCurrentIndex(1);
    const QString chosen = finish->currentText();
    ClickAndAccept(QStringLiteral("unitsButton"), {{"unit", 1}});
    Save(QStringLiteral("inches.spark3d"));
    ASSERT_FALSE(workspace.IsModified());

    Run("file.new");
    EXPECT_EQ(material->currentText(), QStringLiteral("Generic"));
    EXPECT_EQ(workspace.Unit(), spark3d::document::LengthUnit::Millimeter);
    AddBox(1, 1, 1);
    ClickTab(QStringLiteral("inches"));
    EXPECT_EQ(material->currentText(), QStringLiteral("Polycarbonate"));
    EXPECT_EQ(finish->currentText(), chosen);
    EXPECT_EQ(workspace.Unit(), spark3d::document::LengthUnit::Inch);
    EXPECT_FALSE(workspace.IsModified()) << "looking at a document does not change it";
}

TEST_F(DesktopDocumentsTest, AFailedFileBringsTheDocumentBack) {
    const auto body = AddBox(10, 10, 10);
    const QString path = folder.filePath(QStringLiteral("broken.spark3d"));
    QFile file(path);
    ASSERT_TRUE(file.open(QIODevice::WriteOnly));
    file.write("nonsense");
    file.close();
    Answer(QMessageBox::Ok);
    EXPECT_FALSE(workspace.OpenInTab(path));
    EXPECT_EQ(Tabs(), QStringList{"Part1 * <"});
    EXPECT_NEAR(Volume(body), 1000.0, 1e-6);
    EXPECT_TRUE(session.CanUndo());
    EXPECT_NE(Error().find("was not opened"), std::string::npos) << Error();
}

TEST_F(DesktopDocumentsTest, ClosingAsksAboutUnsavedChanges) {
    AddBox(10, 10, 10);
    Run("file.new");
    AddBox(5, 5, 5);
    Answer(QMessageBox::Cancel);
    Run("file.close");
    EXPECT_EQ(Tabs().size(), 2);

    // Save, but then cancel the file dialog: the document has to stay.
    Answer(QMessageBox::Save, []() {
        QTimer::singleShot(0, []() { qobject_cast<QDialog*>(QApplication::activeModalWidget())->reject(); });
    });
    Run("file.close");
    EXPECT_NEAR(session.ListBodies().at(0).volume, 125.0, 1e-6);

    Answer(QMessageBox::Discard);
    Run("file.close");
    EXPECT_EQ(Tabs(), QStringList{"Part1 * <"});
    EXPECT_NEAR(session.ListBodies().at(0).volume, 1000.0, 1e-6);
    Answer(QMessageBox::Discard);
    Run("file.close");
    EXPECT_EQ(Tabs().size(), 1);
    EXPECT_TRUE(session.ListBodies().empty());
    EXPECT_FALSE(workspace.IsModified());
}

TEST_F(DesktopDocumentsTest, TheCrossOnATabClosesThatDocument) {
    AddBox(10, 10, 10);
    Save(QStringLiteral("a.spark3d"));
    Run("file.new");
    AddBox(5, 5, 5);
    Save(QStringLiteral("b.spark3d"));
    workspace.findChildren<QToolButton*>(QStringLiteral("closeDocumentTab")).front()->click();
    QApplication::processEvents();
    EXPECT_EQ(Tabs(), QStringList{"b <"});
    EXPECT_NEAR(session.ListBodies().at(0).volume, 125.0, 1e-6);
}

TEST_F(DesktopDocumentsTest, LeavingTheProgramAsksAboutEveryDocument) {
    AddBox(10, 10, 10);
    Run("file.new");
    AddBox(5, 5, 5);
    int asked = 0;
    Answer(QMessageBox::Discard, [&]() {
        ++asked;
        Answer(QMessageBox::Cancel, [&]() { ++asked; }, 199);
    });
    EXPECT_FALSE(workspace.ConfirmDiscardAll());
    EXPECT_EQ(asked, 2);
    EXPECT_EQ(Tabs().size(), 2) << "nothing is lost when the user stays";
    Answer(QMessageBox::Discard, [&]() { Answer(QMessageBox::Discard, {}, 199); });
    EXPECT_TRUE(workspace.ConfirmDiscardAll());
}

TEST_F(DesktopDocumentsTest, AFileOfAnotherTabIsNotOverwritten) {
    AddBox(10, 10, 10);
    Save(QStringLiteral("a.spark3d"));
    Run("file.new");
    AddBox(5, 5, 5);
    Answer(QMessageBox::Ok, {}, 199);
    QTimer::singleShot(0, [&]() {
        auto* save = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
        ASSERT_NE(save, nullptr);
        save->setOption(QFileDialog::DontConfirmOverwrite);
        save->selectFile(folder.filePath(QStringLiteral("a.spark3d")));
        static_cast<QDialog*>(save)->accept();
    });
    Run("file.save_as");
    EXPECT_NE(Error().find("open in another tab"), std::string::npos) << Error();
    EXPECT_TRUE(workspace.IsModified());
}

TEST_F(DesktopDocumentsTest, EveryChangedDocumentIsCopiedForRecovery) {
    AddBox(10, 10, 10);
    Run("file.new"); // Copies the first one, because it does not change from here on
    AddBox(5, 5, 5);
    workspace.SaveForRecovery();
    const auto copies = [&]() {
        int count = 0;
        const QDir root(folder.filePath(QStringLiteral("recovery")));
        for (const auto& each : root.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
            count += static_cast<int>(QDir(root.filePath(each)).entryList({QStringLiteral("*.json")}).size());
        }
        return count;
    };
    EXPECT_TRUE(QTest::qWaitFor([&]() { return copies() == 2; }, 5000)) << copies();
    Answer(QMessageBox::Discard);
    Run("file.close");
    EXPECT_TRUE(QTest::qWaitFor([&]() { return copies() == 1; }, 5000)) << copies();
}

TEST_F(DesktopDocumentsTest, DocumentsAreShownSideBySide) {
    using spark3d::ui::desktop::DocumentWindow;
    workspace.resize(1400, 900);
    workspace.show();
    const auto windows = [this]() {
        QApplication::processEvents();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        return workspace.findChildren<DocumentWindow*>();
    };
    const auto* view = workspace.findChild<QWidget*>(QStringLiteral("viewArea"));
    AddBox(10, 20, 30);
    Click(QStringLiteral("sideBySideButton"));
    EXPECT_TRUE(windows().isEmpty()) << "there is only one document";
    Run("file.new"); // The next one goes beside it.
    ASSERT_EQ(windows().size(), 1);
    auto* first = windows().front();
    EXPECT_EQ(first->text(), QStringLiteral("Part1 *"));
    EXPECT_LT(first->x(), view->x());
    EXPECT_NEAR(first->width(), view->width(), 3);

    AddBox(5, 5, 5);
    const auto* bar = workspace.findChild<QWidget*>(QStringLiteral("shownWindowTitle"));
    ASSERT_NE(bar, nullptr);
    EXPECT_EQ(bar->findChild<QToolButton*>(QStringLiteral("windowName"))->text(), QStringLiteral("Part2 *"));

    first->click();
    EXPECT_EQ(Tabs(), (QStringList{"Part1 * <", "Part2 *"}));
    ASSERT_EQ(windows().size(), 1);
    EXPECT_GT(windows().front()->x(), view->x()) << "every document keeps its place";

    Click(QStringLiteral("stackWindowsButton"));
    ASSERT_EQ(windows().size(), 1);
    EXPECT_GT(windows().front()->y(), view->y());
    EXPECT_FALSE(workspace.findChild<QToolButton*>(QStringLiteral("sideBySideButton"))->isChecked());

    // A panel stays over the document that it belongs to.
    ClickAndUse(QStringLiteral("unitsButton"), [&](QDialog& panel) {
        QApplication::processEvents();
        const QRect area(view->mapTo(&workspace, QPoint()), view->size());
        EXPECT_TRUE(area.contains(panel.geometry().topLeft()));
        panel.reject();
    });

    Click(QStringLiteral("homeTab"));
    EXPECT_TRUE(windows().isEmpty());
    EXPECT_GT(view->height(), 500);
    ClickTab(QStringLiteral("Part2 *"));
    EXPECT_EQ(windows().size(), 1);
    for (int i = 0; i < 3; ++i) {
        Run("file.new");
    }
    EXPECT_EQ(windows().size(), 4);

    Click(QStringLiteral("stackWindowsButton"));
    EXPECT_TRUE(windows().isEmpty());
    EXPECT_GT(view->height(), 500);
    Click(QStringLiteral("sideBySideButton"));
    QToolButton* cross = nullptr;
    for (auto* each : workspace.findChildren<QToolButton*>(QStringLiteral("closeWindow"))) {
        cross = each; // Of the last one, which has not changed
    }
    ASSERT_NE(cross, nullptr);
    cross->click();
    EXPECT_EQ(windows().size(), 3);
    EXPECT_EQ(Tabs().size(), 4);
}

TEST_F(DesktopDocumentsTest, AnImportFromHomeGetsItsOwnTab) {
    AddBox(10, 20, 30);
    Export(QStringLiteral("exportStepButton"), QStringLiteral("bracket.step"));
    Run("edit.undo");
    AddBox(5, 5, 5);
    workspace.findChild<QToolButton*>(QStringLiteral("homeTab"))->click();
    PickFile(folder.filePath(QStringLiteral("bracket.step")));
    Run("file.import"); // The part that was shown last is not on show, so nothing may be added to it.
    EXPECT_EQ(Tabs(), (QStringList{"Part1 *", "bracket <"})) << Error();
    ASSERT_EQ(session.ListBodies().size(), 1U);
    EXPECT_NEAR(session.ListBodies().front().volume, 6000.0, 1e-6);
    ClickTab(QStringLiteral("Part1 *"));
    ASSERT_EQ(session.ListBodies().size(), 1U);
    EXPECT_NEAR(session.ListBodies().front().volume, 125.0, 1e-6);
}

TEST_F(DesktopDocumentsTest, AnImportBesideAPartAsksWhereToPutIt) {
    AddBox(10, 20, 30);
    Export(QStringLiteral("exportStepButton"), QStringLiteral("bracket.step"));
    const QString file = folder.filePath(QStringLiteral("bracket.step"));
    Answer(QMessageBox::Cancel);
    PickFile(file);
    Run("file.import");
    EXPECT_EQ(session.ListBodies().size(), 1U);
    PickToAdd(file);
    Run("file.import");
    EXPECT_EQ(session.ListBodies().size(), 2U) << Error();
    EXPECT_EQ(Tabs().size(), 1);
    Run("edit.undo");
    Answer(QMessageBox::Yes);
    PickFile(file);
    Run("file.import");
    EXPECT_EQ(Tabs(), (QStringList{"Part1 *", "bracket <"})) << Error();
    EXPECT_EQ(session.ListBodies().size(), 1U);
}

TEST_F(DesktopDocumentsTest, UndoAtHomeLeavesTheHiddenDocumentAlone) {
    AddBox(10, 20, 30);
    workspace.findChild<QToolButton*>(QStringLiteral("homeTab"))->click();
    Run("edit.undo");
    EXPECT_EQ(session.ListBodies().size(), 1U);
    EXPECT_NE(Error().find("not on show"), std::string::npos) << Error();
}
