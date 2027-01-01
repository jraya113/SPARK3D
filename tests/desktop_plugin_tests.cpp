// The Plugins window, and the commands that plugins add.
#include "desktop_test_fixture.hpp"
#include "command_catalog.hpp"
#include "plugin_controller.hpp"
#include "plugin_window.hpp"
#include "settings.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/services/plugins/plugin_answers.hpp"
#include "spark3d/trade/builders.hpp"
#include "spark3d/ui/icons/icon_library.hpp"

#include <QInputDialog>
#include <QListWidget>
#include <QMenu>
#include <QTabWidget>

#include <filesystem>
#include <set>

namespace {

using spark3d::services::plugins::Command;
using spark3d::services::plugins::Field;
using spark3d::services::plugins::FieldKind;
using spark3d::services::plugins::Plugin;
using spark3d::ui::desktop::BundledPlugins;
using spark3d::ui::desktop::PluginController;
using spark3d::ui::desktop::PluginSamples;

class DesktopPluginTest : public DesktopWorkspaceTest {
protected:
    /// Settings and plugins of their own, so that those of whoever runs the tests stay as they are.
    DesktopPluginTest() {
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
        Plugins().Refresh();
    }
    PluginController& Plugins() { return *workspace.findChild<PluginController*>(QStringLiteral("pluginController")); }

    void Use(const Plugin& plugin) {
        const auto added = Plugins().Add(plugin);
        ASSERT_TRUE(added) << added.error;
        ASSERT_FALSE(Plugins().IsOn(plugin.id)) << "nobody has looked at it";
        Plugins().SetOn(plugin.id, true);
        ASSERT_TRUE(Plugins().IsOn(plugin.id));
    }
    static Plugin Sample(const char* id) {
        for (const auto& sample : PluginSamples()) {
            if (sample.id == id) {
                return sample;
            }
        }
        ADD_FAILURE() << id;
        return {};
    }
    /// A plugin "test" whose only command "do" has this script and these fields, written as JSON.
    static Plugin Own(const std::string& script, const std::string& fields = "[]") {
        const std::string manifest = R"({"api":1,"id":"test","name":"Test","version":"1","commands":[{"id":"do","title":"Do It","script":"do.js","fields":)" + fields + "}]}";
        const auto plugin = spark3d::services::plugins::ReadPlugin([&](const std::string& name, std::size_t) -> std::optional<std::string> {
            return name == "addon.json" ? manifest : script;
        });
        EXPECT_TRUE(plugin) << plugin.error;
        return plugin.value;
    }
    bool TabShown() const {
        const auto* ribbon = workspace.findChild<QTabWidget*>(QStringLiteral("InventorRibbon"));
        for (int i = 0; i < ribbon->count(); ++i) {
            if (ribbon->tabText(i) == QStringLiteral("Addons")) {
                return ribbon->isTabVisible(i);
            }
        }
        return false;
    }
    /// Removed buttons are deleted a little later, and are hidden until then.
    bool HasCommand(const char* id) const {
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        return workspace.findChild<QToolButton*>(QString::fromLatin1(id)) != nullptr;
    }
    /// Those that people added
    std::size_t Added() const {
        const auto& all = workspace.findChild<PluginController*>(QStringLiteral("pluginController"))->All();
        return static_cast<std::size_t>(std::count_if(all.begin(), all.end(), [](const auto& entry) { return !entry.plugin || !entry.plugin.value.isBuiltIn; }));
    }
    /// An empty assembly that has a file, so that there is a place for its parts
    void SaveAssembly() {
        Click(QStringLiteral("homeTab"));
        QTimer::singleShot(0, []() {
            auto* ask = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            ASSERT_NE(ask, nullptr);
            ask->accept();
        });
        workspace.findChild<QToolButton*>(QStringLiteral("homeNewAssembly"))->click();
        QApplication::processEvents();
        PickFile(Whole());
        Run("file.save_as");
        ASSERT_TRUE(std::filesystem::exists(Whole().toStdString())) << Error();
    }
    [[nodiscard]] QString Whole() const { return folder.filePath(QStringLiteral("Whole.SPARK")); }
    static std::string Message(QDialog& panel) { return panel.findChild<QLabel*>(QStringLiteral("panelMessage"))->text().toStdString(); }

    QTemporaryDir settings;
    const QString doIt = QStringLiteral("plugin.test.do");
};

} // namespace

TEST_F(DesktopPluginTest, TheSamplesAreWhole) {
    const auto samples = PluginSamples();
    ASSERT_EQ(samples.size(), 2u);
    for (const auto& sample : samples) {
        EXPECT_FALSE(sample.commands.front().icon.empty()) << sample.id;
    }
}

TEST_F(DesktopPluginTest, TheTabIsThereAlwaysAndHasTheCommandsOfThoseThatAreOn) {
    EXPECT_TRUE(TabShown());
    ASSERT_NE(workspace.findChild<QToolButton*>(QStringLiteral("addonsButton")), nullptr);
    EXPECT_FALSE(HasCommand("plugin.divided-tray.make"));
    Use(Sample("divided-tray"));
    EXPECT_TRUE(HasCommand("plugin.divided-tray.make"));
    Plugins().SetOn("divided-tray", false);
    EXPECT_FALSE(HasCommand("plugin.divided-tray.make"));
    Plugins().SetOn("divided-tray", true);
    ASSERT_TRUE(Plugins().Remove("divided-tray"));
    EXPECT_FALSE(HasCommand("plugin.divided-tray.make"));
    EXPECT_TRUE(TabShown());
    EXPECT_EQ(Added(), 0u);
}

TEST_F(DesktopPluginTest, TheNameUnderAGroupIsAsItIsWritten) {
    Plugins().SetOn("cabinets", true);
    const auto captions = workspace.findChild<QTabWidget*>(QStringLiteral("InventorRibbon"))->findChildren<QLabel*>(QStringLiteral("ribbonCaption"));
    EXPECT_TRUE(std::any_of(captions.begin(), captions.end(), [](const QLabel* each) { return each->text() == QStringLiteral("Cabinet & Kitchen Builder"); }));
}

TEST_F(DesktopPluginTest, ATrayIsOneStep) {
    Use(Sample("divided-tray"));
    ClickAndAccept(QStringLiteral("plugin.divided-tray.make"), {{"answer_columns", 4}});
    ASSERT_EQ(session.ListBodies().size(), 1u) << refusal << status;
    const auto tray = session.ListBodies().front();
    const double room = (120.0 - 5 * 2.0) * (80.0 - 3 * 2.0) * 28.0;
    EXPECT_NEAR(tray.volume, 120.0 * 80.0 * 30.0 - room, 0.01);
    EXPECT_GT(session.ListFeatures().size(), 3u) << "ordinary features that can be edited";
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_TRUE(session.ListBodies().empty());
    EXPECT_FALSE(session.CanUndo());
}

TEST_F(DesktopPluginTest, HolesGoOnTheSelectedFace) {
    Use(Sample("hole-circle"));
    const auto plate = AddBox(100, 80, 10, {5, 7, 0});
    const std::string top = Face(plate, {0, 0, 1});
    Select(top);
    ClickAndAccept(QStringLiteral("plugin.hole-circle.drill"), {{"answer_count", 4}});
    ASSERT_TRUE(refusal.empty()) << refusal;
    EXPECT_NEAR(session.GetBodyVolume(plate).value, 80000.0 - 4 * kPi * 2.5 * 2.5 * 10.0, 0.01) << status;
    int round = 0;
    for (const auto& face : session.ListFaces(plate)) {
        if (face.info.surfaceType == FaceSurfaceType::Cylinder) {
            ++round;
            EXPECT_NEAR(std::hypot(face.info.center.x - 55.0, face.info.center.y - 47.0), 20.0, 0.01);
        }
    }
    EXPECT_EQ(round, 4);
}

TEST_F(DesktopPluginTest, AnErrorKeepsThePanelOpenAndThePartAsItWas) {
    Use(Own("model.box(values.size, 10, 10); if (values.size > 5) throw new Error('Too <b>large</b>');",
            R"([{"name":"size","label":"Size","kind":"number","value":9,"min":1,"max":10}])"));
    ClickAndUse(doIt, [&](QDialog& panel) {
        panel.accept();
        EXPECT_TRUE(panel.isVisibleTo(&workspace));
        EXPECT_EQ(Message(panel).find('<'), std::string::npos) << "the text of a plugin is no HTML";
        EXPECT_NE(Message(panel).find("Too"), std::string::npos) << Message(panel);
        EXPECT_TRUE(session.ListBodies().empty());
        panel.findChild<QDoubleSpinBox*>(QStringLiteral("answer_size"))->setValue(4);
        panel.accept();
    });
    ASSERT_EQ(session.ListBodies().size(), 1u);
    EXPECT_NEAR(session.ListBodies().front().volume, 400.0, 1e-6);
}

TEST_F(DesktopPluginTest, ThePanelShowsWhatTheScriptPrintsBeforeOk) {
    Use(Own("model.box(10, 10, 10); print('made', values.name);", R"([{"name":"name","label":"Name","kind":"text","value":"one"}])"));
    ClickAndUse(doIt, [&](QDialog& panel) {
        const auto* text = panel.findChild<QLabel*>(QStringLiteral("pluginText"));
        EXPECT_TRUE(QTest::qWaitFor([&]() { return text->text() == QStringLiteral("made one"); }, 20000)) << text->text().toStdString();
        panel.findChild<QLineEdit*>(QStringLiteral("answer_name"))->setText(QStringLiteral("two"));
        EXPECT_TRUE(QTest::qWaitFor([&]() { return text->text() == QStringLiteral("made two"); }, 20000)) << text->text().toStdString();
        panel.reject();
    });
    EXPECT_TRUE(session.ListBodies().empty()) << "Cancel changes nothing";
    EXPECT_FALSE(session.CanUndo());
}

TEST_F(DesktopPluginTest, StopEndsAScriptThatNeverEnds) {
    Use(Own("model.box(10, 10, 10); while (true) {}"));
    ClickAndUse(doIt, [&](QDialog& panel) {
        QTimer look;
        QObject::connect(&look, &QTimer::timeout, &panel, []() {
            if (auto* waiting = qobject_cast<QProgressDialog*>(QApplication::activeModalWidget())) {
                waiting->findChild<QPushButton*>()->click();
            }
        });
        look.start(50);
        panel.accept();
        EXPECT_NE(Message(panel).find("Stopped"), std::string::npos) << Message(panel);
        panel.reject();
    });
    EXPECT_TRUE(session.ListBodies().empty());
}

TEST_F(DesktopPluginTest, TheWindowAddsSwitchesAndRemoves) {
    QTimer::singleShot(0, [&]() {
        auto* window = QApplication::activeModalWidget();
        ASSERT_NE(window, nullptr);
        auto* list = window->findChild<QListWidget*>(QStringLiteral("pluginList"));
        const int bundled = static_cast<int>(BundledPlugins().size());
        EXPECT_EQ(list->count(), bundled);
        for (auto* action : window->findChild<QPushButton*>(QStringLiteral("addPlugin"))->menu()->actions()) {
            if (action->objectName() == QStringLiteral("sample.hole-circle")) {
                action->trigger();
            }
        }
        ASSERT_EQ(list->count(), bundled + 1);
        auto* item = list->item(bundled);
        EXPECT_EQ(item->checkState(), Qt::Unchecked);
        list->setCurrentItem(item);
        item->setCheckState(Qt::Checked);
        EXPECT_TRUE(Plugins().IsOn("hole-circle"));
        EXPECT_TRUE(window->findChild<QLabel*>(QStringLiteral("pluginDetails"))->text().contains(QStringLiteral("version 1.0")));
        QTimer::singleShot(0, []() {
            auto* question = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            ASSERT_NE(question, nullptr);
            question->button(QMessageBox::Yes)->click();
        });
        window->findChild<QPushButton*>(QStringLiteral("removePlugin"))->click();
        EXPECT_EQ(list->count(), bundled);
        window->findChild<QPushButton*>(QStringLiteral("closePlugins"))->click();
    });
    Click(QStringLiteral("addonsButton"));
    EXPECT_FALSE(Plugins().IsOn("hole-circle"));
    EXPECT_FALSE(HasCommand("plugin.hole-circle.drill"));
}

TEST_F(DesktopPluginTest, ThoseThatComeWithTheProgramAreWholeAndOff) {
    const auto bundled = BundledPlugins();
    ASSERT_EQ(bundled.size(), 5u);
    const auto icons = spark3d::ui::icons::IconNames();
    const auto known = spark3d::trade::BuilderIds();
    std::set<std::string> used;
    for (const auto& entry : bundled) {
        ASSERT_TRUE(entry.plugin) << entry.id << ": " << entry.plugin.error;
        EXPECT_FALSE(Plugins().IsOn(entry.id)) << entry.id;
        EXPECT_FALSE(Plugins().Remove(entry.id)) << entry.id;
        for (const auto& command : entry.plugin.value.commands) {
            EXPECT_TRUE(icons.contains(QString::fromStdString(command.iconName))) << command.iconName;
            EXPECT_TRUE(spark3d::trade::HasBuilder(command.builder)) << command.builder;
            EXPECT_TRUE(used.insert(command.builder).second) << command.builder;
            if (std::any_of(command.fields.begin(), command.fields.end(), [](const auto& field) { return field.kind == FieldKind::Pick; })) {
                continue; // Needs a face.
            }
            const auto answers = spark3d::services::plugins::CompleteAnswers(command, "{}");
            ASSERT_TRUE(answers) << command.builder << ": " << answers.error;
            const auto design = spark3d::trade::Plan(command.builder, answers.value, session);
            EXPECT_TRUE(design) << command.builder << ": " << design.error;
        }
    }
    EXPECT_EQ(used.size(), known.size()) << "every builder has a command";
}

TEST_F(DesktopPluginTest, ACabinetInAPartIsOneStep) {
    Plugins().SetOn("cabinets", true);
    ClickAndAccept(QStringLiteral("plugin.cabinets.cabinet"), {{"answer_shelves", 2}});
    ASSERT_TRUE(refusal.empty()) << refusal;
    EXPECT_EQ(session.ListBodies().size(), 7u) << "two sides, top, bottom, back and two shelves";
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_TRUE(session.ListBodies().empty());
    EXPECT_FALSE(session.CanUndo());
}

TEST_F(DesktopPluginTest, ACabinetInAnAssemblyIsMadeOfParts) {
    SaveAssembly();
    Plugins().SetOn("cabinets", true);
    ClickAndAccept(QStringLiteral("plugin.cabinets.cabinet"), {{"answer_shelves", 2}});
    ASSERT_TRUE(refusal.empty()) << refusal << status;
    const auto placed = session.ListFeatures();
    ASSERT_EQ(placed.size(), 7u) << Error();
    std::set<std::string> files;
    for (const auto& component : placed) {
        EXPECT_EQ(component.type, FeatureType::Component);
        files.insert(component.componentFile);
    }
    EXPECT_LT(files.size(), placed.size()) << "equal panels are the same part";
    EXPECT_EQ(session.ListBodies().size(), 7u);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_TRUE(session.ListFeatures().empty());
    ASSERT_TRUE(session.Redo().ok);
    Run("file.save");
    const auto saved = spark3d::document::LoadDocument(Whole().toStdString());
    ASSERT_TRUE(saved) << saved.error;
    EXPECT_EQ(saved.value.features.size(), 7u);
}

TEST_F(DesktopPluginTest, ANewAddOnMakesAPlateAndReloadTakesItsChanges) {
    const auto made = Plugins().MakeNew("Quick Plate");
    ASSERT_TRUE(made) << made.error;
    EXPECT_EQ(made.value, "quick-plate");
    EXPECT_TRUE(Plugins().IsOn(made.value));
    EXPECT_FALSE(Plugins().MakeNew("Quick Plate")) << "it would replace the first one";
    EXPECT_FALSE(Plugins().MakeNew("Cabinets")) << "the ID of one that comes with Spark Designer";
    ClickAndAccept(QStringLiteral("plugin.quick-plate.make"));
    ASSERT_EQ(session.ListBodies().size(), 1u) << refusal << status;
    EXPECT_NEAR(session.ListBodies().front().volume, (60.0 * 40.0 - kPi * 25.0) * 5.0, 0.1);

    QFile script(PluginController::Folder() + QStringLiteral("/quick-plate/script.js"));
    ASSERT_TRUE(script.open(QIODevice::WriteOnly)) << script.fileName().toStdString();
    script.write("model.box(1, 2, 3);");
    script.close();
    QTimer::singleShot(0, [&]() {
        auto* window = QApplication::activeModalWidget();
        ASSERT_NE(window, nullptr);
        window->findChild<QPushButton*>(QStringLiteral("reloadPlugins"))->click();
        window->findChild<QPushButton*>(QStringLiteral("closePlugins"))->click();
    });
    Click(QStringLiteral("addonsButton"));
    EXPECT_TRUE(Plugins().IsOn(made.value));
    ClickAndAccept(QStringLiteral("plugin.quick-plate.make"));
    ASSERT_EQ(session.ListBodies().size(), 2u) << refusal << status;
    EXPECT_NEAR(session.ListBodies().back().volume, 6.0, 1e-6);
}

TEST_F(DesktopPluginTest, NewAddOnAsksForAName) {
    QTimer::singleShot(0, [&]() {
        auto* window = QApplication::activeModalWidget();
        ASSERT_NE(window, nullptr);
        QTimer::singleShot(0, []() {
            auto* question = qobject_cast<QInputDialog*>(QApplication::activeModalWidget());
            ASSERT_NE(question, nullptr);
            question->setTextValue(QStringLiteral("Lid"));
            question->accept();
        });
        window->findChild<QPushButton*>(QStringLiteral("newPlugin"))->click();
        EXPECT_EQ(window->findChild<QListWidget*>(QStringLiteral("pluginList"))->currentItem()->text(), QStringLiteral("Lid"));
        window->findChild<QPushButton*>(QStringLiteral("closePlugins"))->click();
    });
    Click(QStringLiteral("addonsButton"));
    EXPECT_TRUE(Plugins().IsOn("lid"));
    EXPECT_TRUE(HasCommand("plugin.lid.make"));
}

TEST(CommandCatalogRemoveTest, TheOthersKeepTheirPlace) {
    spark3d::ui::desktop::CommandCatalog catalog;
    for (const char* id : {"a", "b", "c"}) {
        catalog.Add({QString::fromLatin1(id), QString::fromLatin1(id), {}, {}, {}, {}});
    }
    catalog.Remove(QStringLiteral("b"));
    catalog.Remove(QStringLiteral("none"));
    EXPECT_EQ(catalog.All().size(), 2u);
    EXPECT_EQ(catalog.Find(QStringLiteral("b")), nullptr);
    ASSERT_NE(catalog.Find(QStringLiteral("c")), nullptr);
    EXPECT_EQ(catalog.Find(QStringLiteral("c"))->label, QStringLiteral("c"));
}
