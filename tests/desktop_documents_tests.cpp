// Several open documents, each with its own tab
#include "desktop_test_fixture.hpp"

#include "document_window.hpp"
#include "file_dialogs.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QMenu>
#include <QShortcut>
#include <QStandardPaths>
#include <QTimer>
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

TEST_F(DesktopDocumentsTest, TheShownTabIsAlwaysInSight) {
    workspace.resize(700, 600);
    workspace.show();
    const auto isInSight = [&]() {
        QCoreApplication::processEvents();
        QCoreApplication::processEvents();
        const auto* tab = workspace.findChild<QToolButton*>(QStringLiteral("documentTab"));
        const auto* strip = workspace.findChild<QWidget*>(QStringLiteral("documentTabStrip"));
        return !tab->visibleRegion().isEmpty() && tab->visibleRegion().boundingRect().width() == std::min(tab->width(), strip->width());
    };
    for (int i = 0; i < 14; ++i) {
        Run("file.new");
    }
    EXPECT_TRUE(isInSight()) << title;
    AddBox(10, 10, 10);
    Save(QStringLiteral("a part with a much longer name than before.SPARK"));
    EXPECT_TRUE(isInSight()) << title;
    ClickTab(QStringLiteral("Part1"));
    EXPECT_TRUE(isInSight()) << title;
    ClickTab(QStringLiteral("Part9"));
    EXPECT_TRUE(isInSight()) << title;
}

TEST_F(DesktopDocumentsTest, TheModelListKeepsItsOpenRows) {
    AddBox(10, 10, 10);
    ASSERT_NE(Row("Origin"), nullptr);
    ASSERT_FALSE(Row("Origin")->isExpanded());
    Row("Origin")->setExpanded(true);
    Run("file.new");
    ASSERT_NE(Row("Origin"), nullptr);
    Row("Origin")->setExpanded(false);
    ClickTab(QStringLiteral("Part1 *"));
    EXPECT_TRUE(Row("Origin")->isExpanded());
    ClickTab(QStringLiteral("Part2"));
    EXPECT_FALSE(Row("Origin")->isExpanded());
}

TEST_F(DesktopDocumentsTest, NewAndOpenedDocumentsNeverReplaceAnother) {
    Run("file.new"); // Also not an empty one
    EXPECT_EQ(Tabs().size(), 2);
    Run("file.close");
    AddBox(10, 10, 10);
    Save(QStringLiteral("first.SPARK"));
    Run("file.new");
    ASSERT_TRUE(workspace.OpenInTab(folder.filePath(QStringLiteral("first.SPARK")))) << status; // It is open already.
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
    Save(QStringLiteral("inches.SPARK"));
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
    const QString path = folder.filePath(QStringLiteral("broken.SPARK"));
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

TEST_F(DesktopDocumentsTest, ATabIsNamedLikeItsFileWhileTheFileIsBeingOpened) {
    AddBox(10, 10, 10);
    const QString path = folder.filePath(QStringLiteral("housing.stl"));
    QFile file(path);
    ASSERT_TRUE(file.open(QIODevice::WriteOnly));
    file.write("nonsense");
    file.close();
    QStringList meanwhile;
    QString message;
    QTimer waiting;
    QObject::connect(&waiting, &QTimer::timeout, &waiting, [&]() {
        if (auto* box = qobject_cast<QMessageBox*>(QApplication::activeModalWidget())) {
            waiting.stop();
            meanwhile = Tabs();
            message = box->text();
            box->accept();
        }
    });
    waiting.start(10);
    EXPECT_FALSE(workspace.OpenInTab(path));
    EXPECT_EQ(meanwhile, (QStringList{"Part1 *", "housing <"}));
    EXPECT_TRUE(message.startsWith(QStringLiteral("housing.stl was not opened. The file"))) << message.toStdString();
    EXPECT_EQ(Tabs(), QStringList{"Part1 * <"});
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
    Save(QStringLiteral("a.SPARK"));
    Run("file.new");
    AddBox(5, 5, 5);
    Save(QStringLiteral("b.SPARK"));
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
    Save(QStringLiteral("a.SPARK"));
    Run("file.new");
    AddBox(5, 5, 5);
    Answer(QMessageBox::Ok, {}, 199);
    QTimer::singleShot(0, [&]() {
        auto* save = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
        ASSERT_NE(save, nullptr);
        save->setOption(QFileDialog::DontConfirmOverwrite);
        NameFile(*save, folder.filePath(QStringLiteral("a.SPARK")));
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
    QString told;
    const QObject listener; // Ends before the text does
    QObject::connect(&workspace, &spark3d::ui::desktop::DesktopWorkspace::StatusMessage, &listener, [&told](const QString& message) { told = message; });
    Export(QStringLiteral("exportStepButton"), QStringLiteral("bracket.step"));
    EXPECT_TRUE(told.startsWith(QStringLiteral("Exported 1 body to "))) << told.toStdString();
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

TEST_F(DesktopDocumentsTest, EveryImportGetsANewTab) {
    AddBox(10, 20, 30);
    Export(QStringLiteral("exportStepButton"), QStringLiteral("bracket.step"));
    const QString file = folder.filePath(QStringLiteral("bracket.step"));
    AddBox(5, 5, 5);
    PickFile(file);
    Run("file.import");
    EXPECT_EQ(Tabs(), (QStringList{"Part1 *", "bracket <"})) << Error();
    EXPECT_EQ(session.ListBodies().size(), 1U);
    PickFile(file);
    Click(QStringLiteral("importButton")); // Also beside an import that is open
    EXPECT_EQ(Tabs(), (QStringList{"Part1 *", "bracket", "bracket <"})) << Error();
    EXPECT_EQ(session.ListBodies().size(), 1U);

    Run("file.new"); // An empty part that was asked for stays, too.
    PickFile(file);
    Run("file.import");
    EXPECT_EQ(Tabs().size(), 5) << Error();
    ClickTab(QStringLiteral("Part1 *"));
    EXPECT_EQ(session.ListBodies().size(), 2U);

    // From a sheet, the model shows and not its empty sheet.
    for (auto* ribbon : workspace.findChildren<QTabWidget*>()) {
        for (int i = 0; i < ribbon->count(); ++i) {
            if (ribbon->tabText(i) == QStringLiteral("Annotate")) {
                ribbon->setCurrentIndex(i);
            }
        }
    }
    const auto* canvas = workspace.findChild<QWidget*>(QStringLiteral("drawingCanvas"));
    ASSERT_NE(canvas, nullptr);
    ASSERT_FALSE(canvas->parentWidget()->isHidden());
    PickFile(file);
    Run("file.import");
    EXPECT_EQ(Tabs().size(), 6) << Error();
    EXPECT_TRUE(canvas->parentWidget()->isHidden());
}

TEST_F(DesktopDocumentsTest, PartsOfAFileAreAddedOnlyWhenAskedFor) {
    AddBox(10, 20, 30);
    Export(QStringLiteral("exportStepButton"), QStringLiteral("bracket.step"));
    ImportHere(folder.filePath(QStringLiteral("bracket.step")));
    EXPECT_EQ(session.ListBodies().size(), 2U) << Error();
    EXPECT_EQ(Tabs().size(), 1);
    Run("edit.undo");
    EXPECT_EQ(session.ListBodies().size(), 1U);

    workspace.findChild<QToolButton*>(QStringLiteral("homeTab"))->click();
    Run("file.import_here");
    EXPECT_NE(Error().find("not on show"), std::string::npos) << Error();
    EXPECT_EQ(session.ListBodies().size(), 1U);
}

TEST_F(DesktopDocumentsTest, TheCrossIsInsideItsTab) {
    workspace.resize(1200, 800);
    workspace.show();
    AddBox(10, 20, 30);
    const QString name = QStringLiteral("a housing with a name that is a good deal longer than any tab should ever be.step");
    Export(QStringLiteral("exportStepButton"), name);
    PickFile(folder.filePath(name));
    Run("file.import");
    QCoreApplication::processEvents();
    const auto crosses = workspace.findChildren<QToolButton*>(QStringLiteral("closeDocumentTab"));
    ASSERT_EQ(crosses.size(), 2);
    for (const auto* cross : crosses) {
        const auto* tab = qobject_cast<QToolButton*>(cross->parentWidget());
        ASSERT_NE(tab, nullptr);
        EXPECT_TRUE(cross->isVisible());
        EXPECT_TRUE(tab->rect().contains(cross->geometry()));
        const int text = tab->fontMetrics().horizontalAdvance(tab->text());
        EXPECT_GE(cross->x(), 14 + text) << "the cross covers the name " << tab->text().toStdString();
        EXPECT_LT(tab->width(), 330);
    }
    const auto* shown = workspace.findChild<QToolButton*>(QStringLiteral("documentTab"));
    EXPECT_TRUE(shown->toolTip().contains(QStringLiteral("longer than any tab"))) << shown->text().toStdString();

    crosses.front()->click(); // Of the tab that is not on show. It has changes.
    Answer(QMessageBox::Discard);
    QTRY_COMPARE(workspace.findChildren<QToolButton*>(QStringLiteral("closeDocumentTab")).size(), 1);
}

TEST_F(DesktopDocumentsTest, UndoAtHomeLeavesTheHiddenDocumentAlone) {
    AddBox(10, 20, 30);
    workspace.findChild<QToolButton*>(QStringLiteral("homeTab"))->click();
    Run("edit.undo");
    EXPECT_EQ(session.ListBodies().size(), 1U);
    EXPECT_NE(Error().find("not on show"), std::string::npos) << Error();
}

TEST_F(DesktopDocumentsTest, EveryDocumentIsInTheListAndCtrlTabGoesOn) {
    for (int i = 0; i < 11; ++i) {
        Run("file.new");
    }
    EXPECT_EQ(title, "Part12");
    auto* button = workspace.findChild<QToolButton*>(QStringLiteral("documentList"));
    ASSERT_NE(button, nullptr);
    emit button->menu()->aboutToShow();
    ASSERT_EQ(button->menu()->actions().size(), 12);
    EXPECT_TRUE(button->menu()->actions().back()->isChecked());
    button->menu()->actions().at(2)->trigger();
    EXPECT_EQ(title, "Part3");

    const auto press = [&](const QKeySequence& keys) {
        for (auto* shortcut : workspace.findChildren<QShortcut*>()) {
            if (shortcut->key() == keys) {
                emit shortcut->activated();
                return;
            }
        }
        ADD_FAILURE() << keys.toString().toStdString();
    };
    press(QKeySequence(Qt::CTRL | Qt::Key_Tab));
    EXPECT_EQ(title, "Part4");
    press(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Tab));
    EXPECT_EQ(title, "Part3");
}

TEST_F(DesktopDocumentsTest, FileWindowsStartInDocumentsAndThenInTheLastFolder) {
    namespace files = spark3d::ui::desktop::files;
    spark3d::ui::desktop::Settings().remove(QLatin1String(files::kLastFolder));
    EXPECT_EQ(files::StartFolder(), QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation));
    const auto startOf = [&](const char* command) {
        QString start;
        QTimer::singleShot(0, [&]() {
            auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
            ASSERT_NE(dialog, nullptr) << command;
            start = dialog->directory().absolutePath();
            dialog->reject();
        });
        Run(command);
        return start;
    };
    const QString documents = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    if (QDir(documents).exists()) {
        EXPECT_EQ(startOf("file.open"), QDir(documents).absolutePath());
    }
    AddBox(10, 10, 10);
    Save(QStringLiteral("kept.SPARK"));
    EXPECT_EQ(startOf("file.open"), QDir(folder.path()).absolutePath());
    Run("file.new");
    EXPECT_EQ(startOf("file.save_as"), QDir(folder.path()).absolutePath());
    spark3d::ui::desktop::Settings().remove(QLatin1String(files::kLastFolder));
}
