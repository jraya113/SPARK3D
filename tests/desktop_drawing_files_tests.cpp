// Drawings in files of their own, which show several parts
#include "desktop_test_fixture.hpp"
#include "file_preview.hpp"

#include "drawing_canvas.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/sheet_file.hpp"
#include "spark3d/drawing/drawing_file.hpp"
#include "spark3d/ui/sheets/drawing_reader.hpp"

#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPushButton>
#include <QTabBar>
#include <QTabWidget>
#include <QWheelEvent>

namespace {

using spark3d::document::LoadSheetFile;
using spark3d::drawing::FindView;
using spark3d::drawing::Sheet;
using spark3d::ui::desktop::DrawingCanvas;

class DrawingFileTest : public DesktopWorkspaceTest {
protected:
    DrawingFileTest() {
        workspace.resize(1400, 900);
        workspace.show();
        QApplication::processEvents();
    }

    QString Place(const char* name) const { return folder.filePath(QString::fromLatin1(name)); }

    /// Saves a box as a document of its own, which stays open.
    void SavePart(const char* name, double width) {
        Run("file.new");
        AddBox(width, 40, 20);
        PickFile(Place(name));
        Run("file.save_as");
        ASSERT_TRUE(QFile::exists(Place(name))) << status;
    }

    void NewDrawing() {
        QTimer::singleShot(50, &workspace, [&]() {
            auto* ask = workspace.findChild<QDialog*>(QStringLiteral("newDocumentDialog"));
            ASSERT_NE(ask, nullptr);
            ask->accept();
        });
        Click(QStringLiteral("newDrawingAction"));
        QApplication::processEvents();
    }

    DrawingCanvas& Canvas() { return *workspace.findChild<DrawingCanvas*>(QStringLiteral("drawingCanvas")); }
    const Sheet& TheSheet() { return Canvas().CurrentSheet(); }

    void AddBase(const char* file) {
        ClickAndUse(QStringLiteral("baseViewsButton"), [&](QDialog& panel) {
            auto* files = panel.findChild<QComboBox*>(QStringLiteral("file"));
            ASSERT_NE(files, nullptr);
            if (const int known = files->findText(QFileInfo(Place(file)).completeBaseName()); known >= 0) {
                files->setCurrentIndex(known);
            } else {
                PickFile(Place(file));
                panel.findChild<QPushButton*>(QStringLiteral("chooseFile"))->click();
            }
            Accept(panel);
        });
    }

    double WidthOf(std::size_t view) {
        const auto geometry = Canvas().CurrentModel().Geometry(TheSheet(), TheSheet().views.at(view));
        EXPECT_TRUE(geometry->error.empty()) << geometry->error;
        return geometry->high.u - geometry->low.u;
    }

    void SaveDrawing(const char* name) {
        PickFile(Place(name));
        Run("file.save_as");
        ASSERT_TRUE(QFile::exists(Place(name))) << status;
    }

    void ShowDocument(const QString& name) {
        for (auto* tab : workspace.findChildren<QToolButton*>(QStringLiteral("otherDocumentTab"))) {
            if (tab->text().contains(name)) { // An unsaved change is marked in front of the name.
                tab->click();
                return;
            }
        }
        FAIL() << "no document " << name.toStdString();
    }

    QStringList Tabs() const {
        const auto* ribbon = workspace.findChild<QTabWidget*>(QStringLiteral("InventorRibbon"));
        QStringList out;
        for (int i = 0; i < ribbon->count(); ++i) {
            if (ribbon->isTabVisible(i)) {
                out << ribbon->tabText(i);
            }
        }
        return out;
    }

    QTreeWidgetItem* SheetRow(const QString& text) {
        const auto rows = workspace.findChild<QTreeWidget*>(QStringLiteral("drawingBrowser"))->findItems(text, Qt::MatchExactly | Qt::MatchRecursive);
        return rows.isEmpty() ? nullptr : rows.front();
    }

    void ChooseInMenu(const QString& row, const QString& entry, const QString& file = {}) {
        auto* tree = workspace.findChild<QTreeWidget*>(QStringLiteral("drawingBrowser"));
        auto* item = SheetRow(row);
        ASSERT_NE(item, nullptr) << row.toStdString();
        QTimer::singleShot(0, [&]() {
            auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
            ASSERT_NE(menu, nullptr);
            for (auto* action : menu->actions()) {
                if (action->text() == entry) {
                    menu->close();
                    if (!file.isEmpty()) {
                        PickFile(file);
                    }
                    action->trigger();
                    return;
                }
            }
            menu->close();
            ADD_FAILURE() << "no " << entry.toStdString();
        });
        tree->scrollToItem(item);
        emit tree->customContextMenuRequested(tree->visualItemRect(item).center());
        QApplication::processEvents();
    }
};

TEST_F(DrawingFileTest, ASizeOnTheSheetChangesTheOpenPart) {
    SavePart("plate.SPARK", 60);
    NewDrawing();
    AddBase("plate.SPARK");
    ClickAndAccept(QStringLiteral("retrieveDimensionsButton"));
    ASSERT_FALSE(TheSheet().dimensions.empty()) << refusal;
    const auto wide = std::find_if(TheSheet().dimensions.begin(), TheSheet().dimensions.end(), [](const auto& each) { return each.anchors[0].edge.ends_with("/dx"); });
    ASSERT_NE(wide, TheSheet().dimensions.end());
    QTimer::singleShot(0, [&]() {
        auto* panel = OpenDialog();
        ASSERT_NE(panel, nullptr);
        Accept(*panel, {{"inPart", 85.0}});
    });
    emit Canvas().EditRequested(wide->id);
    EXPECT_NEAR(WidthOf(0), 85.0, 1.0e-6) << refusal;
    ShowDocument(QStringLiteral("plate"));
    EXPECT_DOUBLE_EQ(session.ListFeatures().front().parameters.at("dx"), 85.0);
    Run("edit.undo");
    EXPECT_DOUBLE_EQ(session.ListFeatures().front().parameters.at("dx"), 60.0);
}

} // namespace

TEST_F(DrawingFileTest, ANewDrawingIsShownAsAWhole) {
    const auto width = [&]() { return Canvas().ToScreen({100.0, 0.0}).x() - Canvas().ToScreen({0.0, 0.0}).x(); };
    const auto zoomIn = [&]() {
        const QPointF at(300, 200);
        QWheelEvent wheel(at, Canvas().mapToGlobal(at), {}, {0, 960}, Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(&Canvas(), &wheel);
    };
    NewDrawing();
    const double whole = width();
    zoomIn();
    const double zoomed = width();
    ASSERT_GT(zoomed, 1.5 * whole);
    NewDrawing();
    EXPECT_NEAR(width(), whole, 0.05 * whole);
    ShowDocument(QStringLiteral("Drawing2"));
    EXPECT_NEAR(width(), zoomed, 1.0e-6) << "every drawing keeps its own";
    Run("file.close");
    NewDrawing();
    EXPECT_NEAR(width(), whole, 0.05 * whole);
}

TEST_F(DrawingFileTest, OneDrawingShowsSeveralParts) {
    SavePart("plate.SPARK", 60);
    SavePart("bar.SPARK", 30);
    NewDrawing();
    ASSERT_EQ(title, "Drawing4") << status;
    EXPECT_FALSE(workspace.IsModified());
    EXPECT_TRUE(session.ListFeatures().empty());
    ClickAndUse(QStringLiteral("baseViewsButton"), [&](QDialog& panel) {
        EXPECT_EQ(panel.findChild<QComboBox*>(QStringLiteral("file"))->currentText(), QStringLiteral("bar")) << "the part that was open comes first";
        panel.findChild<QLineEdit*>(QStringLiteral("name"))->setText(QStringLiteral("BAR"));
        Accept(panel, {{"label", 1}});
    });
    ASSERT_EQ(TheSheet().views.size(), 1U) << refusal;
    AddBase("plate.SPARK");
    ASSERT_EQ(TheSheet().views.size(), 2U) << refusal;
    EXPECT_DOUBLE_EQ(WidthOf(0), 30.0);
    EXPECT_DOUBLE_EQ(WidthOf(1), 60.0);
    const auto& labels = Canvas().Graphics().labels;
    EXPECT_TRUE(std::any_of(labels.begin(), labels.end(), [](const auto& each) { return each.text.starts_with("BAR"); }));
    EXPECT_NE(SheetRow(QStringLiteral("BAR")), nullptr);
    EXPECT_NE(SheetRow(QStringLiteral("plate")), nullptr);
    EXPECT_TRUE(workspace.IsModified());

    Run("edit.undo");
    EXPECT_EQ(SheetRow(QStringLiteral("plate")), nullptr);
    Run("edit.redo");
    EXPECT_DOUBLE_EQ(WidthOf(1), 60.0);
}

TEST_F(DrawingFileTest, OnlyTheTabsOfDrawingsAreThere) {
    SavePart("plate.SPARK", 60);
    NewDrawing();
    for (const char* gone : {"3D Model", "Sketch", "Inspect", "Environments", "Presentation", "Render"}) {
        EXPECT_FALSE(Tabs().contains(QLatin1String(gone))) << gone;
    }
    for (const char* here : {"Place Views", "Annotate", "View", "Tools"}) {
        EXPECT_TRUE(Tabs().contains(QLatin1String(here))) << here;
    }
    auto* ribbon = workspace.findChild<QTabWidget*>(QStringLiteral("InventorRibbon"));
    for (int i = 0; i < ribbon->count(); ++i) {
        if (ribbon->tabText(i) == QStringLiteral("View")) {
            ribbon->setCurrentIndex(i);
        }
    }
    EXPECT_TRUE(Canvas().isVisible()) << "there is nothing else to look at";
    Run("model.box");
    EXPECT_NE(Error().find("cannot change its models"), std::string::npos) << Error();
    EXPECT_FALSE(session.AddFeature({}).ok);

    ShowDocument(QStringLiteral("plate"));
    EXPECT_FALSE(Canvas().isVisible());
    EXPECT_TRUE(Tabs().contains(QStringLiteral("3D Model")));
    ShowDocument(QStringLiteral("Drawing3"));
    EXPECT_TRUE(Canvas().isVisible());

    // Parts have a tab with this name too.
    for (int i = 0; i < ribbon->count(); ++i) {
        if (ribbon->isTabVisible(i) && ribbon->tabText(i) == QStringLiteral("Annotate")) {
            ribbon->setCurrentIndex(i);
        }
    }
    ShowDocument(QStringLiteral("plate"));
    EXPECT_FALSE(Canvas().isVisible()) << "The model shows, and not an empty sheet";
    EXPECT_EQ(ribbon->tabText(ribbon->currentIndex()), QStringLiteral("3D Model"));
}

TEST_F(DrawingFileTest, TheFileIsSavedAndOpenedAgain) {
    SavePart("plate.SPARK", 60);
    SavePart("bar.SPARK", 30);
    NewDrawing();
    AddBase("bar.SPARK");
    AddBase("plate.SPARK");
    Click(QStringLiteral("partsListButton"));
    SaveDrawing("press Drawing.SPARK");
    EXPECT_FALSE(workspace.IsModified());
    EXPECT_EQ(title, "press Drawing");
    const auto saved = LoadSheetFile(Place("press Drawing.SPARK").toStdString());
    ASSERT_TRUE(saved) << saved.error;
    EXPECT_EQ(saved.value.models.size(), 2U);
    EXPECT_EQ(saved.value.properties.at("drawing").find(folder.path().toStdString()), std::string::npos) << "no folder names in the text";

    // Without the parts in other tabs
    while (workspace.findChild<QToolButton*>(QStringLiteral("otherDocumentTab"))) {
        Click(QStringLiteral("closeAction"));
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }
    Click(QStringLiteral("closeAction"));
    ASSERT_TRUE(workspace.OpenInTab(Place("press Drawing.SPARK"))) << status;
    EXPECT_EQ(title, "press Drawing");
    EXPECT_TRUE(Canvas().isVisible());
    ASSERT_EQ(TheSheet().views.size(), 2U);
    EXPECT_DOUBLE_EQ(WidthOf(0), 30.0);
    EXPECT_DOUBLE_EQ(WidthOf(1), 60.0);
    EXPECT_FALSE(workspace.IsModified());
}

TEST_F(DrawingFileTest, AnOldDrawingIsRenamedAndFindsItsRenamedPart) {
    SavePart("bar.SPARK", 30);
    NewDrawing();
    AddBase("bar.SPARK");
    SaveDrawing("press Drawing.SPARK");
    while (workspace.findChild<QToolButton*>(QStringLiteral("otherDocumentTab"))) {
        Click(QStringLiteral("closeAction"));
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }
    Click(QStringLiteral("closeAction"));
    // As an older version left it. The part was opened since then.
    auto sheets = LoadSheetFile(Place("press Drawing.SPARK").toStdString());
    ASSERT_TRUE(sheets) << sheets.error;
    ASSERT_EQ(sheets.value.models.size(), 1U);
    sheets.value.models.begin()->second = spark3d::document::ComponentFileName(Place("bar.spark3d").toStdString());
    ASSERT_TRUE(spark3d::document::SaveSheetFile(sheets.value, Place("press.spark3ddraw").toStdString()));
    ASSERT_TRUE(QFile::remove(Place("press Drawing.SPARK")));

    ASSERT_TRUE(workspace.OpenInTab(Place("press.spark3ddraw"))) << status;
    EXPECT_TRUE(QFile::exists(Place("press.SPARK"))) << "no model has this name";
    EXPECT_FALSE(QFile::exists(Place("press.spark3ddraw")));
    ASSERT_EQ(TheSheet().views.size(), 1U);
    EXPECT_DOUBLE_EQ(WidthOf(0), 30.0);
}

TEST_F(DrawingFileTest, AViewerReadsTheSameSheet) {
    // The phone shows drawings without this workspace.
    SavePart("plate.SPARK", 60);
    SavePart("bar.SPARK", 30);
    NewDrawing();
    AddBase("bar.SPARK");
    AddBase("plate.SPARK");
    Click(QStringLiteral("partsListButton"));
    ClickAndAccept(QStringLiteral("retrieveDimensionsButton"));
    SaveDrawing("press Drawing.SPARK");
    const auto shown = Export(QStringLiteral("exportDrawingDxfButton"), QStringLiteral("here.dxf"));

    QString problem;
    const QImage preview = spark3d::ui::desktop::PreviewOf(Place("press Drawing.SPARK").toStdString(), 300, problem);
    EXPECT_EQ(std::max(preview.width(), preview.height()), 300) << problem.toStdString();
    EXPECT_NE(preview.width(), preview.height()) << "a sheet of paper";
    const auto read = spark3d::ui::sheets::LoadDrawing(Place("press Drawing.SPARK").toStdString());
    ASSERT_TRUE(read) << read.error;
    EXPECT_TRUE(read.value.problems.empty()) << read.value.problems.front();
    ASSERT_TRUE(spark3d::drawing::ExportDxf(read.value.Compose(0), Place("there.dxf").toStdString()));
    QFile there(Place("there.dxf"));
    ASSERT_TRUE(there.open(QIODevice::ReadOnly));
    EXPECT_GT(shown.count("LINE"), 20);
    EXPECT_EQ(shown, there.readAll());
}

TEST_F(DrawingFileTest, TheDrawingFollowsItsParts) {
    SavePart("plate.SPARK", 60);
    NewDrawing();
    AddBase("plate.SPARK");
    ChooseInMenu(QStringLiteral("plate"), QStringLiteral("Open"));
    ASSERT_EQ(title, "plate");
    AddBox(100, 40, 20);
    ShowDocument(QStringLiteral("Drawing3"));
    EXPECT_DOUBLE_EQ(WidthOf(0), 100.0) << "also before it is saved";
}

TEST_F(DrawingFileTest, AMissingPartCanBeReplaced) {
    SavePart("plate.SPARK", 60);
    SavePart("bar.SPARK", 30);
    NewDrawing();
    AddBase("plate.SPARK");
    SaveDrawing("press Drawing.SPARK");
    Click(QStringLiteral("closeAction"));
    ShowDocument(QStringLiteral("plate"));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    Click(QStringLiteral("closeAction"));
    ASSERT_TRUE(QFile::remove(Place("plate.SPARK")));
    ASSERT_TRUE(workspace.OpenInTab(Place("press Drawing.SPARK"))) << status;
    EXPECT_NE(Error().find("plate.SPARK is not where"), std::string::npos) << Error();
    ASSERT_EQ(TheSheet().views.size(), 1U) << "the view waits for the part";

    ChooseInMenu(QStringLiteral("plate (missing)"), QStringLiteral("Replace Model..."), Place("bar.SPARK"));
    EXPECT_DOUBLE_EQ(WidthOf(0), 30.0) << Error();
    EXPECT_TRUE(workspace.IsModified());
    EXPECT_NE(SheetRow(QStringLiteral("bar")), nullptr);
}

TEST_F(DrawingFileTest, ADrawingInsideAPartMovesIntoItsOwnFile) {
    SavePart("plate.SPARK", 60);
    QTimer::singleShot(50, &workspace, [&]() { workspace.findChild<QDialog*>(QStringLiteral("newDocumentDialog"))->accept(); });
    Click(QStringLiteral("openDrawingButton"));
    ClickAndUse(QStringLiteral("baseViewsButton"), [&](QDialog& panel) {
        EXPECT_EQ(panel.findChild<QComboBox*>(QStringLiteral("file")), nullptr);
        Accept(panel, {{"dimensions", 1}});
    });
    const auto dimensions = TheSheet().dimensions.size();
    ASSERT_GT(dimensions, 0U);
    PickFile(Place("plate Drawing.SPARK"));
    Click(QStringLiteral("saveDrawingAsFileAction"));
    ASSERT_TRUE(QFile::exists(Place("plate Drawing.SPARK"))) << status;
    EXPECT_FALSE(workspace.IsModified());
    EXPECT_EQ(TheSheet().dimensions.size(), dimensions);
    EXPECT_TRUE(Canvas().Graphics().lost.empty()) << "the dimensions still find their edges";
    EXPECT_DOUBLE_EQ(WidthOf(0), 60.0);
}

TEST_F(DrawingFileTest, APartWithoutAFileIsSavedFirst) {
    AddBox(60, 40, 20);
    Answer(QMessageBox::Cancel);
    Click(QStringLiteral("newDrawingAction"));
    EXPECT_NE(title.rfind("Drawing", 0), 0U);
    EXPECT_EQ(session.ListBodies().size(), 1U);
}

TEST_F(DrawingFileTest, DrawingFilesArePrinted) {
    SavePart("plate.SPARK", 60);
    NewDrawing();
    AddBase("plate.SPARK");
    SaveDrawing("press Drawing.SPARK");
    EXPECT_TRUE(Export(QStringLiteral("exportDrawingButton"), QStringLiteral("press.pdf")).startsWith("%PDF")) << status;
    // From another document, so that the drawing is read from its file
    Click(QStringLiteral("closeAction"));
    ASSERT_EQ(title, "plate");
    const QString all = Place("all.pdf");
    ClickAndUse(QStringLiteral("printDrawingsButton"), [&](QDialog& panel) {
        PickFile(Place("press Drawing.SPARK"));
        panel.findChild<QPushButton*>(QStringLiteral("addFiles"))->click();
        EXPECT_EQ(panel.findChild<QListWidget*>(QStringLiteral("documents"))->count(), 3) << "two are open";
        PickFile(all);
        Accept(panel, {{"target", 1}});
    });
    QFile pdf(all);
    ASSERT_TRUE(pdf.open(QIODevice::ReadOnly)) << status << Error();
    EXPECT_TRUE(pdf.readAll().contains("/Count 1")) << "the parts have no drawing of its own";
    EXPECT_EQ(session.ListBodies().size(), 1U);
}
