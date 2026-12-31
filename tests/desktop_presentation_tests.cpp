#include "desktop_test_fixture.hpp"

#include "drawing_canvas.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/presentation_file.hpp"
#include "spark3d/package/documents.hpp"

#include <QDir>
#include <QDirIterator>
#include <QListWidget>
#include <QTabWidget>

namespace {

using spark3d::document::LoadPresentation;
using spark3d::document::ParseViews;
using spark3d::document::PresentationViews;

class DesktopPresentationTest : public DesktopWorkspaceTest {
protected:
    QString Model() const { return folder.filePath(QStringLiteral("press.SPARK")); }
    QString Show() const { return Model() + QStringLiteral("/presentations/press.SPARK"); }

    void SaveModel(int boxes) {
        for (int i = 0; i < boxes; ++i) {
            AddBox(10, 10, 10, {0, 0, 20.0 * i});
        }
        PickFile(Model());
        Run("file.save_as");
    }

    /// An open presentation of a model with this many bodies.
    void MakePresentation(int boxes = 2) {
        SaveModel(boxes);
        Click(QStringLiteral("savePresentationButton"));
        ASSERT_EQ(title, "press") << status;
        ASSERT_NE(Row("Solid Bodies (" + std::to_string(boxes) + ")"), nullptr);
    }

    PresentationViews Views() const {
        return ParseViews(session.Record(spark3d::document::kPresentationRecord)).value;
    }

    /// Waits until the steps have been found.
    void UseManual(const std::function<void(QDialog&)>& use) {
        QTimer wait;
        QObject::connect(&wait, &QTimer::timeout, &wait, [&]() {
            auto* open = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (open && open->objectName() == QStringLiteral("assemblyManualDialog")) {
                wait.stop();
                use(*open);
            }
        });
        wait.start(5);
        Click(QStringLiteral("assemblyManualButton"));
        EXPECT_FALSE(wait.isActive()) << "The steps were never shown. " << status;
    }

    void ShowTab(int index) {
        QList<QToolButton*> tabs;
        for (const char* name : {"documentTab", "otherDocumentTab"}) {
            tabs << workspace.findChildren<QToolButton*>(QLatin1String(name));
        }
        // The shown one is first in this list, and there are two.
        ASSERT_EQ(tabs.size(), 2);
        tabs[index]->click();
    }

    void DoubleClick(const std::string& row) {
        auto* item = Row(row);
        ASSERT_NE(item, nullptr) << row;
        emit item->treeWidget()->itemDoubleClicked(item, 0);
        QApplication::processEvents();
    }

    bool TabIsVisible(const QString& name) const {
        const auto* ribbon = workspace.findChild<QTabWidget*>(QStringLiteral("InventorRibbon"));
        for (int i = 0; i < ribbon->count(); ++i) {
            if (ribbon->tabText(i) == name) {
                return ribbon->isTabVisible(i);
            }
        }
        ADD_FAILURE() << "no tab " << name.toStdString();
        return false;
    }
};

} // namespace

TEST_F(DesktopPresentationTest, AnAssemblyIsSavedAsAPresentation) {
    MakePresentation();
    const auto saved = LoadPresentation(Show().toStdString());
    ASSERT_TRUE(saved) << saved.error;
    EXPECT_EQ(QFileInfo(QString::fromStdString(saved.value.model)), QFileInfo(Model()));
    ASSERT_EQ(saved.value.views.views.size(), 2u);
    EXPECT_EQ(saved.value.views.views[0].name, "Assembled");
    EXPECT_EQ(saved.value.views.views[0].spacing, 0.0);
    EXPECT_EQ(saved.value.views.views[1].name, "Exploded");
    EXPECT_EQ(saved.value.views.views[1].spacing, 100.0);
    EXPECT_EQ(saved.value.shown, 2);

    EXPECT_FALSE(workspace.IsModified());
    EXPECT_TRUE(Row("Exploded")->font(0).bold());
    EXPECT_EQ(Row("Origin"), nullptr);
    EXPECT_TRUE(TabIsVisible(QStringLiteral("Presentation")));
    EXPECT_TRUE(TabIsVisible(QStringLiteral("Drawing")));
    EXPECT_FALSE(TabIsVisible(QStringLiteral("3D Model")));
    EXPECT_FALSE(workspace.findChild<QToolButton*>(QStringLiteral("documentTab"))->icon().isNull());
    ShowTab(1); // The model
    EXPECT_TRUE(workspace.findChild<QToolButton*>(QStringLiteral("documentTab"))->icon().isNull());
    EXPECT_TRUE(TabIsVisible(QStringLiteral("3D Model")));
    EXPECT_NE(Row("Origin"), nullptr);
}

TEST_F(DesktopPresentationTest, ItsViewsAreDrawnOnSheets) {
    MakePresentation();
    ClickAndUse(QStringLiteral("baseViewsButton"), [&](QDialog& panel) {
        const auto* parts = panel.findChild<QComboBox*>(QStringLiteral("arrangement"));
        ASSERT_NE(parts, nullptr);
        EXPECT_EQ(parts->count(), 2);
        EXPECT_EQ(parts->currentText(), QStringLiteral("Exploded"));
        Accept(panel, {{"orientation", 0}});
    });
    auto& canvas = *workspace.findChild<spark3d::ui::desktop::DrawingCanvas*>(QStringLiteral("drawingCanvas"));
    ASSERT_EQ(canvas.CurrentSheet().views.size(), 1U) << refusal;
    EXPECT_EQ(canvas.CurrentSheet().views[0].arrangement, 2);
    const auto geometry = canvas.CurrentModel().Geometry(canvas.CurrentSheet(), canvas.CurrentSheet().views[0]);
    EXPECT_GT(geometry->high.v - geometry->low.v, 31.0);
}

TEST_F(DesktopPresentationTest, TheModelIsSavedFirst) {
    AddBox(10, 10, 10);
    Answer(QMessageBox::Cancel);
    Click(QStringLiteral("savePresentationButton"));
    EXPECT_FALSE(spark3d::package::IsThere(Show().toStdString()));

    // The answer is followed by a file dialog for the model. The presentation goes into the same file.
    Answer(QMessageBox::Save, [this]() {
        QTimer::singleShot(0, [this]() {
            auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
            ASSERT_NE(dialog, nullptr);
            NameFile(*dialog, Model());
            static_cast<QDialog*>(dialog)->accept();
        });
    });
    Click(QStringLiteral("savePresentationButton"));
    ASSERT_TRUE(QFile::exists(Model()));
    ASSERT_TRUE(spark3d::package::IsThere(Show().toStdString())) << status;
    ASSERT_EQ(Views().views.size(), 1u); // A single body has nothing to explode.
    Click(QStringLiteral("presentationExplodeButton"));
    EXPECT_NE(Error().find("only one part"), std::string::npos) << Error();
}

TEST_F(DesktopPresentationTest, ThePresentationCannotChangeTheModel) {
    MakePresentation();
    Run("model.box");
    EXPECT_NE(Error().find("cannot change its model"), std::string::npos) << Error();
    const auto result = session.SetGlobalParameter("a", "1");
    EXPECT_FALSE(result.ok);
    EXPECT_FALSE(workspace.IsModified());
    Run("file.new");
    EXPECT_TRUE(session.SetGlobalParameter("a", "1").ok);
}

TEST_F(DesktopPresentationTest, EachViewKeepsWhatIsChangedInIt) {
    MakePresentation(3);
    Click(QStringLiteral("newViewButton"));
    ASSERT_EQ(Views().views.size(), 3u) << status;
    EXPECT_TRUE(Row("View")->font(0).bold());
    EXPECT_TRUE(workspace.IsModified());
    Select("body_1");
    Run("view.hide");
    EXPECT_EQ(Views().views[2].hidden, std::vector<std::string>{"body_1"});
    EXPECT_TRUE(Views().views[1].hidden.empty());

    DoubleClick("Exploded");
    EXPECT_TRUE(workspace.HiddenBodies().empty());
    EXPECT_TRUE(Row("Exploded")->font(0).bold());
    DoubleClick("View");
    EXPECT_EQ(workspace.HiddenBodies(), std::set<std::string>{"body_1"});

    Run("edit.undo");
    EXPECT_TRUE(workspace.HiddenBodies().empty());
    Run("edit.redo");
    Run("file.save");
    EXPECT_EQ(title, "press");
    Run("file.close");
    ASSERT_TRUE(workspace.OpenInTab(Show()));
    EXPECT_EQ(workspace.HiddenBodies(), std::set<std::string>{"body_1"});

    // Undoing the new view shows another one.
    Click(QStringLiteral("newViewButton"));
    EXPECT_NE(Row("View 2"), nullptr);
    Run("edit.undo");
    EXPECT_EQ(Row("View 2"), nullptr);
    EXPECT_TRUE(Row("Assembled")->font(0).bold());
}

TEST_F(DesktopPresentationTest, ViewsAreRenamedAndDeleted) {
    MakePresentation();
    Row("Exploded")->setText(0, QStringLiteral("  Apart "));
    QApplication::processEvents();
    EXPECT_EQ(Views().views[1].name, "Apart");
    Row("Apart")->setText(0, QStringLiteral(" "));
    QApplication::processEvents();
    EXPECT_NE(Row("Apart"), nullptr);

    auto* browser = workspace.findChild<QTreeWidget*>(QStringLiteral("modelBrowser"));
    workspace.show();
    workspace.activateWindow();
    ASSERT_TRUE(QTest::qWaitForWindowActive(&workspace));
    const auto remove = [&](const std::string& name) {
        browser->setFocus();
        ASSERT_TRUE(browser->hasFocus());
        browser->setCurrentItem(Row(name));
        workspace.findChild<QAction*>(QStringLiteral("model.delete_heal"))->trigger();
    };
    remove("Apart");
    EXPECT_EQ(Views().views.size(), 1u) << status;
    EXPECT_TRUE(Row("Assembled")->font(0).bold());
    remove("Assembled");
    EXPECT_EQ(Views().views.size(), 1u);
    EXPECT_NE(Error().find("at least one view"), std::string::npos) << Error();
}

TEST_F(DesktopPresentationTest, FollowsTheChangesOfTheModel) {
    MakePresentation();
    Click(QStringLiteral("openModelButton"));
    AddBox(10, 10, 10, {50, 0, 0});
    QTest::qWait(20); // For another time stamp
    Run("file.save");
    ShowTab(1); // Back to the presentation
    EXPECT_EQ(session.ListBodies().size(), 3u) << status;
    EXPECT_FALSE(workspace.IsModified());
    EXPECT_EQ(Views().views.size(), 2u);
    EXPECT_FALSE(session.SetGlobalParameter("a", "1").ok);

    // Changes to the views stay when the model is read again.
    Click(QStringLiteral("newViewButton"));
    Click(QStringLiteral("updatePresentationButton"));
    EXPECT_NE(status.find("press.SPARK"), std::string::npos) << status;
    EXPECT_EQ(Views().views.size(), 3u);
    EXPECT_TRUE(workspace.IsModified());
}

TEST_F(DesktopPresentationTest, AMissingModelIsLookedFor) {
    MakePresentation();
    const QString alone = folder.filePath(QStringLiteral("show.SPARK")); // Inside its file, the model would always be there.
    PickFile(alone);
    Run("file.save_as");
    Run("file.close");
    Run("file.close");
    const QString moved = folder.filePath(QStringLiteral("other.SPARK"));
    ASSERT_TRUE(QFile::rename(Model(), moved));
    Answer(QMessageBox::Cancel);
    EXPECT_FALSE(workspace.OpenInTab(alone));
    EXPECT_TRUE(session.ListBodies().empty());

    Answer(QMessageBox::Yes, [&]() { PickFile(moved); });
    ASSERT_TRUE(workspace.OpenInTab(alone)) << status;
    EXPECT_EQ(session.ListBodies().size(), 2u);
    EXPECT_TRUE(workspace.IsModified()); // The new place of the model is not saved yet.
    Run("file.save");
    EXPECT_FALSE(workspace.IsModified());
    EXPECT_EQ(QFileInfo(QString::fromStdString(LoadPresentation(alone.toStdString()).value.model)), QFileInfo(moved));
}

TEST_F(DesktopPresentationTest, NewPresentationAsksForAModel) {
    SaveModel(2);
    Run("file.close");
    QTimer::singleShot(0, [this]() {
        auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
        ASSERT_NE(dialog, nullptr);
        NameFile(*dialog, Model());
        static_cast<QDialog*>(dialog)->accept();
    });
    workspace.findChild<QAction*>(QStringLiteral("newPresentationAction"))->trigger();
    EXPECT_EQ(Views().views.size(), 2u) << status;
}

TEST_F(DesktopPresentationTest, ACrashLosesNoViews) {
    const QString copies = folder.filePath(QStringLiteral("recovery"));
    workspace.SetRecoveryFolder(copies);
    MakePresentation();
    Click(QStringLiteral("newViewButton"));
    workspace.SaveForRecovery();
    const auto files = [&]() {
        QStringList out;
        for (QDirIterator it(copies, {QStringLiteral("*.spark3d"), QStringLiteral("*.json")}, QDir::Files, QDirIterator::Subdirectories); it.hasNext();) {
            out << it.next();
        }
        return out;
    };
    ASSERT_TRUE(QTest::qWaitFor([&]() { return files().size() == 2; }, 5000));
    const QString left = copies + QStringLiteral("/crashed");
    const auto found = files();
    ASSERT_TRUE(QDir().mkpath(left));
    for (const auto& file : found) {
        ASSERT_TRUE(QFile::copy(file, left + QLatin1Char('/') + QFileInfo(file).fileName()));
    }
    Answer(QMessageBox::Discard);
    Run("file.close");
    QTimer::singleShot(0, []() {
        auto* dialog = QApplication::activeModalWidget();
        ASSERT_NE(dialog, nullptr);
        dialog->findChild<QPushButton*>(QStringLiteral("recoveryRestore"))->click();
    });
    workspace.OfferRecovery();
    EXPECT_EQ(Views().views.size(), 3u) << status;
    EXPECT_TRUE(Row("View")->font(0).bold());
    EXPECT_TRUE(workspace.IsModified());
    EXPECT_FALSE(session.SetGlobalParameter("a", "1").ok);
    Run("file.save");
    EXPECT_EQ(LoadPresentation(Show().toStdString()).value.views.views.size(), 3u);
}

TEST_F(DesktopPresentationTest, SpacingLinesAndCameraBelongToTheView) {
    auto* view = new spark3d::viewport::ViewportWidget;
    workspace.AttachViewport(view);
    workspace.resize(1200, 800);
    workspace.show();
    ASSERT_TRUE(QTest::qWaitForWindowExposed(&workspace));
    QObject::connect(&workspace, &DesktopWorkspace::DocumentMutated, view, [&]() { view->SyncDocument(session); });
    MakePresentation();
    EXPECT_TRUE(view->ShowsExplodedView());
    ClickAndUse(QStringLiteral("presentationExplodeButton"), [&](QDialog& panel) { Accept(panel, {{"spacing", 250}, {"trails", 0}}); });
    EXPECT_EQ(Views().views[1].spacing, 250.0) << status;
    EXPECT_FALSE(Views().views[1].trails);
    ClickAndUse(QStringLiteral("presentationExplodeButton"), [&](QDialog& panel) {
        panel.findChild<QDoubleSpinBox*>(QStringLiteral("spacing"))->setValue(10);
        panel.reject();
    });
    EXPECT_EQ(Views().views[1].spacing, 250.0);

    EXPECT_FALSE(Views().views[1].camera);
    view->SetStandardView(spark3d::viewport::StandardView::Top);
    Click(QStringLiteral("saveViewCameraButton"));
    ASSERT_TRUE(Views().views[1].camera);
    const auto camera = view->CaptureCameraState();
    DoubleClick("Assembled");
    view->FinishTurn();
    EXPECT_NE(view->CaptureCameraState().position, camera.position);
    DoubleClick("Exploded");
    view->FinishTurn();
    const auto again = view->CaptureCameraState();
    for (std::size_t i = 0; i < 3; ++i) {
        EXPECT_NEAR(again.position[i], camera.position[i], 1e-6);
    }
    workspace.AttachViewport(nullptr);
    delete view;
}

TEST_F(DesktopPresentationTest, TheManualOfAViewKeepsItsSteps) {
    if (!workspace.findChild<QToolButton*>(QStringLiteral("assemblyManualButton"))) {
        GTEST_SKIP() << "This build has no presentation module";
    }
    MakePresentation(3);
    const QString pdf = folder.filePath(QStringLiteral("manual.pdf"));
    UseManual([&](QDialog& dialog) {
        ASSERT_EQ(dialog.objectName(), QStringLiteral("assemblyManualDialog"));
        auto* steps = dialog.findChild<QListWidget*>(QStringLiteral("manualSteps"));
        ASSERT_GE(steps->count(), 2);
        const int before = steps->count();
        steps->setCurrentRow(1);
        dialog.findChild<QPushButton*>(QStringLiteral("stepUp"))->click();
        EXPECT_EQ(steps->currentRow(), 0);
        auto* name = dialog.findChild<QLineEdit*>(QStringLiteral("stepTitle"));
        name->clear();
        QTest::keyClicks(name, QStringLiteral("Start here"));
        EXPECT_TRUE(steps->item(0)->text().startsWith(QStringLiteral("1. Start here"))) << steps->item(0)->text().toStdString();
        steps->setCurrentRow(1);
        dialog.findChild<QPushButton*>(QStringLiteral("joinSteps"))->click();
        EXPECT_EQ(steps->count(), before - 1);
        PickFile(pdf);
        dialog.accept();
    });
    QFile file(pdf);
    ASSERT_TRUE(file.open(QIODevice::ReadOnly)) << status << Error();
    EXPECT_TRUE(file.read(4) == "%PDF");
    const auto views = Views();
    ASSERT_NE(views.Find(2), nullptr);
    const auto kept = views.Find(2)->steps;
    ASSERT_FALSE(kept.empty());
    EXPECT_EQ(kept.front().title, "Start here");
    EXPECT_TRUE(workspace.IsModified());

    UseManual([&](QDialog& dialog) {
        const auto* steps = dialog.findChild<QListWidget*>(QStringLiteral("manualSteps"));
        EXPECT_EQ(steps->count(), static_cast<int>(kept.size()));
        EXPECT_TRUE(steps->item(0)->text().contains(QStringLiteral("Start here")));
        dialog.findChild<QPushButton*>(QStringLiteral("suggestSteps"))->click();
        EXPECT_FALSE(steps->item(0)->text().contains(QStringLiteral("Start here")));
        dialog.reject();
    });
    EXPECT_EQ(Views().Find(2)->steps, kept) << "Cancel changes nothing";
}

TEST_F(DesktopPresentationTest, KeepsWhatAnotherProgramAdded) {
    MakePresentation();
    const auto show = Show().toStdString();
    Run("file.close");
    auto read = LoadPresentation(show);
    ASSERT_TRUE(read) << read.error;
    auto& step = read.value.views.views[1].steps.emplace_back();
    step.title = "Press it in";
    step.bodies = {session.ListBodies().empty() ? "body_1" : session.ListBodies().front().id};
    step.id = "s1";
    step.text = "Slowly.";
    step.attachments = {{"picture", "press.png", ""}};
    read.value.others["author"] = "[1,2]";
    read.value.properties["planner"] = "{\"a\":1}";
    ASSERT_EQ(spark3d::package::SaveAt(show, spark3d::package::Kind::Presentation,
                                       {{"presentation.json", spark3d::package::OpenAt(show)->Read("presentation.json").value(), 2},
                                        {"media/press.png", "a picture"}}),
              "");
    ASSERT_TRUE(SavePresentation(read.value, show)); // Takes the picture along

    ASSERT_TRUE(workspace.OpenInTab(Show())) << status << Error();
    Row("Assembled")->setText(0, QStringLiteral("Together"));
    QApplication::processEvents();
    Run("file.save");
    const auto kept = LoadPresentation(show);
    ASSERT_TRUE(kept) << kept.error;
    EXPECT_EQ(kept.value.views.views[0].name, "Together") << status << Error();
    EXPECT_EQ(kept.value.views.views[1].steps, read.value.views.views[1].steps);
    EXPECT_EQ(kept.value.others, read.value.others);
    EXPECT_EQ(kept.value.properties.at("planner"), "{\"a\":1}");
    const auto picture = [&]() { return spark3d::package::OpenAt(show)->Read("media/press.png").value_or(std::string()); };
    EXPECT_EQ(picture(), "a picture");

    // The view with the picture is deleted, and comes back with it.
    auto* browser = workspace.findChild<QTreeWidget*>(QStringLiteral("modelBrowser"));
    workspace.show();
    workspace.activateWindow();
    ASSERT_TRUE(QTest::qWaitForWindowActive(&workspace));
    browser->setFocus();
    browser->setCurrentItem(Row("Exploded"));
    workspace.findChild<QAction*>(QStringLiteral("model.delete_heal"))->trigger();
    ASSERT_EQ(Views().views.size(), 1U) << status << Error();
    Run("file.save");
    EXPECT_EQ(picture(), "");
    Run("edit.undo");
    ASSERT_EQ(Views().views.size(), 2U);
    Run("file.save");
    EXPECT_EQ(picture(), "a picture");
}
