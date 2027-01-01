// The model browser and its menus, the tabs that fit a document, the Home page and the properties
#include "desktop_test_fixture.hpp"
#include "sketch_model_fixture.hpp"
#include "spark3d/document/bill_of_materials.hpp"
#include "spark3d/document/browser_notes.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/linked_file.hpp"
#include "spark3d/document/project_properties.hpp"

#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QPlainTextEdit>
#include <QTabBar>
#include <QTabWidget>
#include <QTableWidget>

namespace {

using spark3d::document::BrowserNotes;
using spark3d::document::ReadBrowserNotes;
using spark3d::tests::Drawing;
namespace param = spark3d::document::param;

class DesktopBrowserTest : public DesktopWorkspaceTest {
protected:
    DesktopBrowserTest() {
        workspace.resize(1360, 900);
        workspace.show();
        QApplication::processEvents();
    }

    QTreeWidget* Tree() { return workspace.findChild<QTreeWidget*>(QStringLiteral("modelBrowser")); }
    BrowserNotes Notes() const { return ReadBrowserNotes(session); }

    QStringList Tabs() const {
        const auto* ribbon = workspace.findChild<QTabWidget*>(QStringLiteral("InventorRibbon"));
        QStringList out;
        for (int i = 0; ribbon != nullptr && i < ribbon->count(); ++i) {
            if (ribbon->isTabVisible(i)) {
                out << ribbon->tabText(i);
            }
        }
        return out;
    }

    static QStringList TextsOf(const QMenu& menu) {
        QStringList out;
        for (const auto* action : menu.actions()) {
            if (!action->isSeparator()) {
                out << action->text();
            }
        }
        return out;
    }

    /// Right-clicks a row and hands its menu to `use`.
    void RightClick(const std::string& row, const std::function<void(QMenu&)>& use) {
        auto* item = Row(row);
        ASSERT_NE(item, nullptr) << row;
        for (auto* above = item->parent(); above != nullptr; above = above->parent()) {
            above->setExpanded(true);
        }
        Tree()->scrollToItem(item);
        bool saw = false;
        QTimer::singleShot(0, [&]() {
            auto* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
            if (menu != nullptr) {
                saw = true;
                use(*menu);
                menu->close();
            }
        });
        emit Tree()->customContextMenuRequested(Tree()->visualItemRect(item).center());
        QApplication::processEvents();
        EXPECT_TRUE(saw) << "no menu for " << row;
    }

    /// Picks an entry of the menu of a row.
    void Choose(const std::string& row, const QString& entry) {
        RightClick(row, [&](QMenu& menu) {
            for (auto* action : menu.actions()) {
                if (action->text() == entry) {
                    ASSERT_TRUE(action->isEnabled()) << entry.toStdString();
                    action->trigger();
                    return;
                }
            }
            ADD_FAILURE() << "no " << entry.toStdString() << " in " << TextsOf(menu).join(QLatin1Char('|')).toStdString();
        });
        QApplication::processEvents();
    }

    /// Opens a window through `open`, and hands it to `use`, which has to close it.
    void WithWindow(const char* name, const std::function<void()>& open, const std::function<void(QDialog&)>& use) {
        bool saw = false;
        const std::function<void(int)> look = [&](int tries) {
            QTimer::singleShot(10, &workspace, [&, tries]() {
                auto* window = qobject_cast<QDialog*>(QApplication::activeModalWidget());
                if (window != nullptr && window->objectName() == QLatin1String(name)) {
                    saw = true;
                    use(*window);
                } else if (tries > 0) {
                    look(tries - 1);
                }
            });
        };
        look(100);
        open();
        EXPECT_TRUE(QTest::qWaitFor([&]() { return saw; }, 2000)) << name;
    }

    std::string Add(const FeatureNode& f) {
        const auto result = session.AddFeature(f);
        EXPECT_TRUE(result.ok) << result.error;
        workspace.RefreshFromDocument();
        return result.ok ? result.affectedFeatureIds.at(0) : std::string();
    }

    /// A sketch with one size, and a solid made from it.
    std::string AddSolidFromSketch() {
        auto drawing = Drawing().Rect({0, 0}, {40, 20}).Data();
        spark3d::document::SketchConstraint width;
        width.id = drawing.nextId++;
        width.kind = spark3d::document::SketchConstraintKind::HorizontalDistance;
        width.points = {drawing.points[0].id, drawing.points[1].id};
        width.value = 40.0;
        drawing.constraints = {width};
        FeatureNode sketch;
        sketch.type = FeatureType::Sketch;
        sketch.name = "Sketch1";
        sketch.sketch = std::make_shared<const spark3d::document::SketchData>(drawing);
        sketch.parameters = {{param::kPlane, static_cast<double>(spark3d::document::StandardPlane::XY)}, {param::kOffset, 0.0}};
        const auto id = Add(sketch);
        FeatureNode solid;
        solid.type = FeatureType::ExtrudeSketch;
        solid.name = "Extrusion1";
        solid.referenceFeatureId = id;
        solid.parameters = {{param::kDistance, 5.0}};
        Add(solid);
        return id;
    }

    /// Two placed copies of a block, held together.
    void AddAssembly() {
        DocumentSession part;
        FeatureNode f;
        f.type = FeatureType::Box;
        f.parameters = {{"dx", 40}, {"dy", 30}, {"dz", 10}};
        ASSERT_TRUE(part.AddFeature(f).ok);
        ASSERT_TRUE(spark3d::document::StoreProjectProperties(part, {"B-7", "C", "", "", ""}).ok);
        const auto path = folder.filePath(QStringLiteral("block.SPARK")).toStdString();
        ASSERT_TRUE(spark3d::document::SaveDocument(part.ExportState(), path).ok);
        spark3d::document::ComponentLibrary library;
        for (const double y : {0.0, 100.0}) {
            FeatureNode placed;
            placed.type = FeatureType::Component;
            placed.name = y > 0.0 ? "block:2" : "block:1";
            placed.componentFile = path;
            placed.component = library.Load(path);
            placed.origin = {0.0, y, 0.0};
            placed.parameters = {{param::kGrounded, y > 0.0 ? 0.0 : 1.0}};
            Add(placed);
        }
        FeatureNode mate;
        mate.type = FeatureType::Constraint;
        mate.name = "Mate1";
        mate.targetBodyId = session.ListBodies()[0].id;
        mate.targetFaceId = Face(mate.targetBodyId, up);
        mate.toolBodyId = session.ListBodies()[1].id;
        mate.toolFaceId = Face(mate.toolBodyId, {0, 0, -1});
        Add(mate);
    }
};

TEST_F(DesktopBrowserTest, TheTabsFitTheDocument) {
    const QStringList part = Tabs();
    EXPECT_TRUE(part.contains(QStringLiteral("3D Model")));
    EXPECT_TRUE(part.contains(QStringLiteral("Sheet Metal")));
    EXPECT_TRUE(part.contains(QStringLiteral("Environments")));
    for (const char* name : {"Sketch", "Assemble", "Presentation", "Simulate", "Rocket", "Render"}) {
        EXPECT_FALSE(part.contains(QString::fromLatin1(name))) << name;
    }
    Click(QStringLiteral("openRenderButton"));
    EXPECT_TRUE(Tabs().contains(QStringLiteral("Render")));
    workspace.RefreshFromDocument();
    EXPECT_TRUE(Tabs().contains(QStringLiteral("Render"))) << "it stays until it is closed";
    auto* ribbon = workspace.findChild<QTabWidget*>(QStringLiteral("InventorRibbon"));
    ribbon->currentWidget()->findChild<QToolButton*>(QStringLiteral("finishEnvironmentButton"))->click();
    EXPECT_FALSE(Tabs().contains(QStringLiteral("Render")));
    Click(QStringLiteral("openRenderButton"));
    Click(QStringLiteral("homeTab"));
    Run("file.new");
    EXPECT_FALSE(Tabs().contains(QStringLiteral("Render"))) << "only the last document had it open";
    EXPECT_EQ(ribbon->tabText(ribbon->currentIndex()), QStringLiteral("3D Model"));

    AddAssembly();
    EXPECT_TRUE(Tabs().contains(QStringLiteral("Assemble")));
    EXPECT_FALSE(Tabs().contains(QStringLiteral("Sheet Metal")));
}

TEST_F(DesktopBrowserTest, TheHomePageStartsEveryKindOfDocument) {
    Click(QStringLiteral("homeTab"));
    QStringList tabs = Tabs();
    tabs.removeAll(QStringLiteral("Spark Vault")); // Only where the program has a vault
    EXPECT_EQ(tabs, (QStringList{QStringLiteral("Tools"), QStringLiteral("Addons")}));
    const auto start = [&](const char* name) {
        WithWindow("newDocumentDialog", [&]() { workspace.findChild<QToolButton*>(QString::fromLatin1(name))->click(); },
                   [](QDialog& ask) { ask.accept(); });
        QApplication::processEvents();
    };
    auto* ribbon = workspace.findChild<QTabWidget*>(QStringLiteral("InventorRibbon"));
    start("homeNewSheetMetal");
    EXPECT_EQ(ribbon->tabText(ribbon->currentIndex()), QStringLiteral("Sheet Metal"));
    Click(QStringLiteral("homeTab"));
    start("homeNewAssembly");
    EXPECT_EQ(ribbon->tabText(ribbon->currentIndex()), QStringLiteral("Assemble"));
    EXPECT_TRUE(session.ListFeatures().empty());

    // It is still an assembly after saving and opening it.
    const QString file = folder.filePath(QStringLiteral("frame.SPARK"));
    PickFile(file);
    Run("file.save_as");
    Run("file.new");
    EXPECT_FALSE(Tabs().contains(QStringLiteral("Assemble")));
    ASSERT_TRUE(workspace.OpenFile(file));
    EXPECT_TRUE(Tabs().contains(QStringLiteral("Assemble")));
}

TEST_F(DesktopBrowserTest, RecentFilesCanBeSearched) {
    for (const char* name : {"bracket.SPARK", "lid.SPARK"}) {
        PickFile(folder.filePath(QString::fromLatin1(name)));
        AddBox(10, 10, 10);
        Run("file.save_as");
    }
    Click(QStringLiteral("homeTab"));
    auto* recent = workspace.findChild<QListWidget*>(QStringLiteral("recentFiles"));
    const auto shown = [&]() {
        QStringList out;
        for (int i = 0; i < recent->count(); ++i) {
            if (!recent->item(i)->isHidden()) {
                out << recent->item(i)->text().section(QLatin1Char('\n'), 0, 0);
            }
        }
        return out;
    };
    EXPECT_TRUE(shown().contains(QStringLiteral("lid.SPARK")));
    workspace.findChild<QLineEdit*>(QStringLiteral("recentSearch"))->setText(QStringLiteral("BRACK"));
    EXPECT_EQ(shown(), QStringList{QStringLiteral("bracket.SPARK")});
    auto* kinds = workspace.findChild<QComboBox*>(QStringLiteral("recentKind"));
    kinds->setCurrentIndex(kinds->findData(QStringLiteral("presentation")));
    EXPECT_TRUE(shown().isEmpty());
}

TEST_F(DesktopBrowserTest, BodiesAreRenamedInTheList) {
    const auto body = AddBox(10, 10, 10);
    auto* row = Row("Solid1");
    ASSERT_NE(row, nullptr);
    row->setText(0, QStringLiteral("Lid"));
    QApplication::processEvents();
    EXPECT_EQ(Notes().bodyNames.at(body), "Lid");
    ASSERT_NE(Row("Lid"), nullptr) << status;
    Run("edit.undo");
    EXPECT_NE(Row("Solid1"), nullptr);
}

TEST_F(DesktopBrowserTest, FoldersTidyTheListUp) {
    AddBox(10, 10, 10);
    AddBox(10, 10, 10, {50, 0, 0});
    const auto features = session.ListFeatures();
    const auto nameOf = [](const FeatureNode& f) { return f.name.empty() ? f.id : f.name; };
    const std::string first = nameOf(features[0]);
    Choose(first, QStringLiteral("Add to New Folder"));
    auto* folderRow = Row("Folder1");
    ASSERT_NE(folderRow, nullptr) << status;
    EXPECT_EQ(folderRow->childCount(), 1);
    ASSERT_NE(Row(first), nullptr);
    EXPECT_EQ(Row(first)->parent(), folderRow);
    EXPECT_EQ(session.ListFeatures()[0].id, features[0].id) << "the order stays";
    Choose(first, QStringLiteral("Take out of the Folder"));
    EXPECT_EQ(Row("Folder1"), nullptr) << "an empty folder goes";
    Choose(first, QStringLiteral("Add to New Folder"));
    Choose("Folder1", QStringLiteral("Remove Folder"));
    EXPECT_EQ(Row("Folder1"), nullptr);
    EXPECT_EQ(session.ListFeatures().size(), 2u);
}

TEST_F(DesktopBrowserTest, TheFilterLeavesRowsOut) {
    AddSolidFromSketch();
    auto* button = workspace.findChild<QToolButton*>(QStringLiteral("browserFilter"));
    ASSERT_NE(button, nullptr);
    const auto toggle = [&](const QString& text) {
        for (auto* action : button->menu()->actions()) {
            if (action->text() == text) {
                action->trigger();
                return;
            }
        }
        ADD_FAILURE() << text.toStdString();
    };
    EXPECT_FALSE(Row("Sketch1")->isHidden());
    toggle(QStringLiteral("Hide Sketches"));
    EXPECT_TRUE(Row("Sketch1")->isHidden());
    EXPECT_FALSE(Row("Extrusion1")->isHidden());
    workspace.RefreshFromDocument();
    EXPECT_TRUE(Row("Sketch1")->isHidden()) << "also after a change";
    toggle(QStringLiteral("Show Everything"));
    EXPECT_FALSE(Row("Sketch1")->isHidden());
}

TEST_F(DesktopBrowserTest, SketchesAreSharedShownAndMeasured) {
    const auto sketch = AddSolidFromSketch();
    ASSERT_NE(Row("Sketch1"), nullptr);
    EXPECT_EQ(Row("Sketch1")->parent(), Row("Extrusion1"));
    Choose("Sketch1", QStringLiteral("Share Sketch"));
    EXPECT_TRUE(Notes().sharedSketches.contains(sketch)) << status;
    // It is at the top, and still below the feature that uses it.
    EXPECT_EQ(Tree()->findItems(QStringLiteral("Sketch1"), Qt::MatchExactly | Qt::MatchRecursive).size(), 2);
    Choose("Sketch1", QStringLiteral("Share Sketch"));
    Choose("Sketch1", QStringLiteral("Visibility"));
    EXPECT_TRUE(Notes().sketchShown.at(sketch));
    Choose("Sketch1", QStringLiteral("Visibility"));
    EXPECT_TRUE(Notes().sketchShown.empty());
    EXPECT_TRUE(Row("Extrusion1")->isExpanded()) << "rows stay open after a change";
    Choose("Sketch1", QStringLiteral("Dimension Visibility"));
    EXPECT_TRUE(Notes().sketchDimensions.contains(sketch));
}

TEST_F(DesktopBrowserTest, ADoubleClickOpensASketchThatAFeatureUses) {
    AddSolidFromSketch();
    workspace.resize(1200, 800);
    workspace.show();
    QTest::qWait(50);
    auto* row = Row("Sketch1");
    ASSERT_NE(row, nullptr);
    Row("Extrusion1")->setExpanded(true);
    row->setSelected(true); // As after a first look at it
    const QPoint at = Tree()->visualItemRect(row).center();
    QTest::mouseClick(Tree()->viewport(), Qt::LeftButton, {}, at);
    QTest::mouseDClick(Tree()->viewport(), Qt::LeftButton, {}, at);
    QTest::qWait(QApplication::doubleClickInterval() + 100);
    EXPECT_TRUE(workspace.SketchState().open);
    EXPECT_EQ(Tree()->viewport()->findChild<QLineEdit*>(), nullptr) << "it is not being renamed";
}

TEST_F(DesktopBrowserTest, ASketchIsRedefinedOnAnotherPlane) {
    const auto sketch = AddSolidFromSketch();
    EXPECT_NEAR(session.ListBodies()[0].bounds.SizeZ(), 5.0, 1e-3);
    Choose("Sketch1", QStringLiteral("Redefine"));
    emit Tree()->itemClicked(Row("XZ Plane"), 0);
    QApplication::processEvents();
    EXPECT_TRUE(Error().empty()) << Error();
    EXPECT_EQ(session.GetFeature(sketch)->parameters.at(param::kPlane), static_cast<double>(spark3d::document::StandardPlane::XZ));
    ASSERT_EQ(session.ListBodies().size(), 1u);
    EXPECT_NEAR(session.ListBodies()[0].bounds.SizeY(), 5.0, 1e-3) << "the solid follows";
    EXPECT_EQ(session.ListFeatures().size(), 2u);
    EXPECT_EQ(workspace.findChild<QWidget*>(QStringLiteral("sketchCanvas")), nullptr) << "no sketch is opened";
}

TEST_F(DesktopBrowserTest, TheMenuOfABodyHidesAndExportsIt) {
    const auto first = AddBox(10, 10, 10);
    AddBox(20, 20, 20, {50, 0, 0});
    RightClick("Solid1", [&](QMenu& menu) {
        const QStringList texts = TextsOf(menu);
        for (const char* text : {"Visibility", "Isolate", "Rename", "Color...", "Measure", "Export...", "Material...", "Properties..."}) {
            EXPECT_TRUE(texts.contains(QString::fromLatin1(text))) << text;
        }
    });
    Choose("Solid1", QStringLiteral("Visibility"));
    EXPECT_TRUE(workspace.HiddenBodies().contains(first));
    Choose("Solid1", QStringLiteral("Visibility"));
    EXPECT_TRUE(workspace.HiddenBodies().empty());

    const QString file = folder.filePath(QStringLiteral("one.step"));
    WithWindow("QFileDialog", [&]() { Choose("Solid1", QStringLiteral("Export...")); }, [&](QDialog& dialog) {
        auto* save = qobject_cast<QFileDialog*>(&dialog);
        ASSERT_NE(save, nullptr);
        for (const auto& filter : save->nameFilters()) {
            if (filter.contains(QStringLiteral("*.step"))) {
                save->selectNameFilter(filter);
            }
        }
        NameFile(*save, file);
        dialog.accept();
    });
    ASSERT_TRUE(workspace.OpenFile(file)) << Error();
    ASSERT_EQ(session.ListBodies().size(), 1u) << "only the chosen body";
    EXPECT_NEAR(session.ListBodies()[0].volume, 1000.0, 1e-3);
}

TEST_F(DesktopBrowserTest, PropertiesAreKeptWithTheDocument) {
    const auto body = AddBox(10, 10, 10);
    const std::string document = Tree()->topLevelItem(0)->text(0).toStdString();
    WithWindow("propertiesWindow", [&]() { Choose(document, QStringLiteral("Properties...")); }, [&](QDialog& window) {
        EXPECT_EQ(window.findChild<QLabel*>(QStringLiteral("propertiesKind"))->text(), QStringLiteral("Part"));
        window.findChild<QLineEdit*>(QStringLiteral("propertiesPartNumber"))->setText(QStringLiteral("A-100"));
        window.findChild<QLineEdit*>(QStringLiteral("propertiesRevision"))->setText(QStringLiteral("B"));
        window.accept();
    });
    const auto kept = spark3d::document::ParseProjectProperties(session.Record(spark3d::document::kProjectRecord));
    EXPECT_EQ(kept.partNumber, "A-100") << status;
    EXPECT_EQ(kept.revision, "B");

    WithWindow("propertiesWindow", [&]() { Choose("Solid1", QStringLiteral("Properties...")); }, [&](QDialog& window) {
        EXPECT_TRUE(window.findChild<QLabel*>(QStringLiteral("propertiesSize"))->text().contains(QStringLiteral("10")));
        window.findChild<QLineEdit*>(QStringLiteral("propertiesName"))->setText(QStringLiteral("Lid"));
        window.accept();
    });
    EXPECT_EQ(NameOf(body), "Lid");
}

TEST_F(DesktopBrowserTest, OwnPropertiesAreTyped) {
    AddBox(10, 10, 10);
    const std::string document = Tree()->topLevelItem(0)->text(0).toStdString();
    WithWindow("propertiesWindow", [&]() { Choose(document, QStringLiteral("Properties...")); }, [&](QDialog& window) {
        auto* table = window.findChild<QTableWidget*>(QStringLiteral("ownProperties"));
        ASSERT_NE(table, nullptr);
        for (QWidget* page = table; page; page = page->parentWidget()) {
            if (auto* pages = qobject_cast<QTabWidget*>(page->parentWidget() ? page->parentWidget()->parentWidget() : nullptr)) {
                pages->setCurrentWidget(page);
                break;
            }
        }
        window.findChild<QPushButton*>(QStringLiteral("addProperty"))->click();
        ASSERT_EQ(table->rowCount(), 1);
        for (int column = 0; column < 2; ++column) {
            table->setCurrentCell(0, column);
            table->editItem(table->item(0, column));
            auto* editor = table->viewport()->findChildren<QLineEdit*>().value(table->viewport()->findChildren<QLineEdit*>().size() - 1);
            ASSERT_NE(editor, nullptr);
            editor->setText(column == 0 ? QStringLiteral("Coating") : QStringLiteral("Zinc"));
            QTest::keyClick(editor, Qt::Key_Return);
            QApplication::processEvents();
        }
        window.accept();
    });
    const auto kept = spark3d::document::ParseProjectProperties(session.Record(spark3d::document::kProjectRecord));
    ASSERT_EQ(kept.own.size(), 1u) << status;
    EXPECT_EQ(kept.own[0].name, "Coating");
    EXPECT_EQ(kept.own[0].value, "Zinc");
}

TEST_F(DesktopBrowserTest, RelationshipsAreListedBelowTheirParts) {
    AddAssembly();
    auto* modes = workspace.findChild<QTabBar*>(QStringLiteral("browserMode"));
    ASSERT_NE(modes, nullptr);
    EXPECT_FALSE(modes->isHidden());
    ASSERT_NE(Row("Relationships (1)"), nullptr);
    auto* first = Row("block:1");
    ASSERT_NE(first, nullptr);
    ASSERT_EQ(first->childCount(), 2);
    EXPECT_EQ(first->child(0)->text(0), QStringLiteral("Origin"));
    EXPECT_EQ(first->child(1)->text(0), QStringLiteral("Mate1 (block:2)"));
    modes->setCurrentIndex(1);
    EXPECT_EQ(Row("Relationships (1)"), nullptr);
    EXPECT_NE(Row("Mate1"), nullptr);
    EXPECT_NE(Row("End of Part"), nullptr);
    modes->setCurrentIndex(0);

    RightClick("block:2", [&](QMenu& menu) {
        const QStringList texts = TextsOf(menu);
        for (const char* text : {"Open Part", "Edit in Place", "Replace Part...", "Grounded", "Relationships", "Visibility", "Isolate", "Properties..."}) {
            EXPECT_TRUE(texts.contains(QString::fromLatin1(text))) << text;
        }
    });
    Choose("block:2", QStringLiteral("Grounded"));
    EXPECT_EQ(session.ListFeatures()[1].parameters.at(param::kGrounded), 1.0) << status;

    const auto lines = spark3d::document::BillOfMaterials(session, "", "Plain", [](const std::string&, const auto*) { return 1000.0; });
    ASSERT_EQ(lines.size(), 1u);
    EXPECT_EQ(lines[0].partNumber, "B-7") << "from the properties of the part";
}

TEST_F(DesktopBrowserTest, TheFolderOfAPartIsOpened) {
    QStringList opened;
    workspace.SetFolderOpener([&opened](const QString& file) {
        opened << file;
        return true;
    });
    const QString entry = QStringLiteral("Open File Location");
    AddAssembly();
    const std::string top = Tree()->topLevelItem(0)->text(0).toStdString();
    RightClick(top, [&](QMenu& menu) {
        const auto* action = menu.findChild<QAction*>(QStringLiteral("openLocationAction"));
        ASSERT_NE(action, nullptr);
        EXPECT_FALSE(action->isEnabled()) << "it has no file yet";
    });
    const QString block = QString::fromStdString(session.ListFeatures()[1].componentFile);
    Choose("block:2", entry);
    EXPECT_EQ(opened, QStringList{block});
    ASSERT_TRUE(QFile::remove(block));
    Choose("block:2", entry);
    EXPECT_EQ(opened.size(), 2) << "the folder is still there";
    EXPECT_NE(status.find("not there any more"), std::string::npos) << status;

    // A file on another computer is not even looked at before a yes.
    auto state = session.ExportState();
    state.features[1].componentFile = "//server/parts/block.SPARK";
    state.features[1].notLoaded = true;
    ASSERT_TRUE(session.LoadState(state).ok);
    workspace.RefreshFromDocument();
    int asked = 0;
    spark3d::document::SetServerQuestion([&asked](const std::string& server) {
        EXPECT_EQ(server, "server");
        ++asked;
        return false;
    });
    Choose("block:2", entry);
    spark3d::document::SetServerQuestion({});
    EXPECT_EQ(asked, 1);
    EXPECT_EQ(opened.size(), 2);
}

TEST_F(DesktopBrowserTest, TheFolderOfTheOpenDocumentIsOpened) {
    QStringList opened;
    workspace.SetFolderOpener([&opened](const QString& file) {
        opened << file;
        return true;
    });
    AddBox(20, 20, 20);
    const QString file = folder.filePath(QStringLiteral("plate, 5 & 6.SPARK"));
    ASSERT_TRUE(spark3d::document::SaveDocument(session.ExportState(), file.toStdString()));
    ASSERT_TRUE(workspace.OpenFile(file)) << Error();
    Choose(Tree()->topLevelItem(0)->text(0).toStdString(), QStringLiteral("Open File Location"));
    EXPECT_EQ(opened, QStringList{file});
}

} // namespace
