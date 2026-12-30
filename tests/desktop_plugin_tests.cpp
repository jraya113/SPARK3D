// The Plugins window, and the commands that plugins add.
#include "desktop_test_fixture.hpp"
#include "command_catalog.hpp"
#include "plugin_controller.hpp"
#include "plugin_window.hpp"
#include "settings.hpp"

#include <QListWidget>
#include <QMenu>
#include <QTabWidget>

namespace {

using spark3d::services::plugins::Command;
using spark3d::services::plugins::Field;
using spark3d::services::plugins::FieldKind;
using spark3d::services::plugins::Plugin;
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
    EXPECT_TRUE(Plugins().All().empty());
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
        EXPECT_EQ(list->count(), 0);
        for (auto* action : window->findChild<QPushButton*>(QStringLiteral("addPlugin"))->menu()->actions()) {
            if (action->objectName() == QStringLiteral("sample.hole-circle")) {
                action->trigger();
            }
        }
        ASSERT_EQ(list->count(), 1);
        EXPECT_EQ(list->item(0)->checkState(), Qt::Unchecked);
        list->item(0)->setCheckState(Qt::Checked);
        EXPECT_TRUE(Plugins().IsOn("hole-circle"));
        EXPECT_TRUE(window->findChild<QLabel*>(QStringLiteral("pluginDetails"))->text().contains(QStringLiteral("version 1.0")));
        QTimer::singleShot(0, []() {
            auto* question = qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
            ASSERT_NE(question, nullptr);
            question->button(QMessageBox::Yes)->click();
        });
        window->findChild<QPushButton*>(QStringLiteral("removePlugin"))->click();
        EXPECT_EQ(list->count(), 0);
        window->findChild<QPushButton*>(QStringLiteral("closePlugins"))->click();
    });
    Click(QStringLiteral("addonsButton"));
    EXPECT_FALSE(Plugins().IsOn("hole-circle"));
    EXPECT_FALSE(HasCommand("plugin.hole-circle.drill"));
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
