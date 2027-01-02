// The Workspace button: which tabs, panels and inputs show for a trade and a level.
#include "desktop_test_fixture.hpp"
#include "ribbon_builder.hpp"
#include "ribbon_preset_controller.hpp"
#include "sketch_model_fixture.hpp"

#include <QLabel>
#include <QLineEdit>
#include <QSettings>
#include <QTabWidget>
#include <QTest>

namespace {

namespace shell = spark3d::ui::shell;
using spark3d::ui::desktop::DropButton;
using spark3d::ui::desktop::RibbonPresetController;

class DesktopPresetsTest : public DesktopWorkspaceTest {
protected:
    ~DesktopPresetsTest() override { Presets().Choose(shell::Trade::General, shell::Level::Expert); }

    std::string AddSketch(const spark3d::tests::Drawing& drawing) {
        FeatureNode f;
        f.type = FeatureType::Sketch;
        f.sketch = std::make_shared<const spark3d::document::SketchData>(drawing.Data());
        f.parameters = {{spark3d::document::param::kPlane, static_cast<double>(spark3d::document::StandardPlane::XY)}};
        const auto result = session.AddFeature(f);
        EXPECT_TRUE(result.ok) << result.error;
        workspace.RefreshFromDocument();
        return result.ok ? result.affectedFeatureIds.at(0) : std::string();
    }

    QTabWidget& Ribbon() { return *workspace.findChild<QTabWidget*>(QStringLiteral("InventorRibbon")); }
    RibbonPresetController& Presets() { return *RibbonPresetController::Of(Ribbon()); }
    QToolButton* Button(const char* name) { return Ribbon().findChild<QToolButton*>(QString::fromLatin1(name)); }

    QStringList Tabs() {
        QStringList names;
        for (int i = 0; i < Ribbon().count(); ++i) {
            if (Ribbon().isTabVisible(i)) {
                names << Ribbon().tabText(i);
            }
        }
        return names;
    }

    /// Every place of the ribbon, as the presets name them.
    std::set<std::string> Places() {
        std::set<std::string> all;
        for (int i = 0; i < Ribbon().count(); ++i) {
            const auto tab = Ribbon().tabText(i).toStdString();
            all.insert(tab);
            for (const auto* caption : Ribbon().widget(i)->findChildren<QLabel*>(QStringLiteral("ribbonCaption"))) {
                const auto panel = tab + "/" + caption->text().toStdString();
                all.insert(panel);
                for (auto* button : caption->parentWidget()->findChildren<QToolButton*>()) {
                    const auto* list = dynamic_cast<const DropButton*>(button);
                    for (const auto& name : list ? list->Names() : QStringList{button->objectName()}) {
                        all.insert(panel + "/" + name.toStdString());
                    }
                }
            }
        }
        return all;
    }
};

} // namespace

TEST_F(DesktopPresetsTest, EveryNameInThePresetsIsInTheRibbon) {
    const auto places = Places();
    for (const auto& named : shell::NamedPlaces()) {
        EXPECT_TRUE(places.contains(named)) << named;
    }
}

TEST_F(DesktopPresetsTest, ATradeHidesItsTabsAndKeepsTheCommands) {
    workspace.show();
    const auto all = Tabs();
    ASSERT_TRUE(all.contains(QStringLiteral("Sheet Metal")));
    EXPECT_FALSE(Button("formButton")->isHidden());

    Presets().Choose(shell::Trade::Printing, shell::Level::Expert);
    EXPECT_FALSE(Tabs().contains(QStringLiteral("Sheet Metal")));
    // Another window starts with the same choice.
    EXPECT_EQ(QSettings(QSettings::IniFormat, QSettings::UserScope, "SPARK3D", "Desktop").value(QStringLiteral("ribbon/trade")).toString(), QStringLiteral("3d-printing"));

    // A hidden command still runs.
    bool opened = false;
    QTimer::singleShot(0, [&]() {
        if (auto* panel = OpenDialog()) {
            opened = panel->windowTitle().contains(QStringLiteral("Sheet Metal Defaults"));
            panel->reject();
        }
    });
    auto* search = workspace.findChild<QLineEdit*>(QStringLiteral("commandSearch"));
    search->setText(QStringLiteral("Sheet Metal Defaults"));
    QTest::keyClick(search, Qt::Key_Return);
    EXPECT_TRUE(opened) << status;

    Presets().Choose(shell::Trade::General, shell::Level::Expert);
    EXPECT_EQ(Tabs(), all);
}

TEST_F(DesktopPresetsTest, ANewPartBeginsOnTheTabOfItsTrade) {
    workspace.show();
    const auto now = [this]() { return Ribbon().tabText(Ribbon().currentIndex()); };
    Presets().Choose(shell::Trade::SheetMetal, shell::Level::Expert);
    Run("file.new");
    EXPECT_EQ(now(), QStringLiteral("Sheet Metal"));
#ifdef SPARK3D_HAS_BUILDINGS
    Presets().Choose(shell::Trade::Building, shell::Level::Expert);
    Run("file.new");
    EXPECT_EQ(now(), QStringLiteral("Building"));
    EXPECT_TRUE(Tabs().contains(QStringLiteral("Building")));
    // The tab can be closed like in every other workspace.
    Ribbon().currentWidget()->findChild<QToolButton*>(QStringLiteral("finishEnvironmentButton"))->click();
    EXPECT_EQ(now(), QStringLiteral("3D Model"));
    EXPECT_FALSE(Tabs().contains(QStringLiteral("Building")));
#endif
    Presets().Choose(shell::Trade::General, shell::Level::Expert);
    Run("file.new");
    EXPECT_EQ(now(), QStringLiteral("3D Model"));
}

TEST_F(DesktopPresetsTest, SimpleShowsTheUsualCommandsOnly) {
    workspace.show();
    Presets().Choose(shell::Trade::General, shell::Level::Simple);
    EXPECT_FALSE(Tabs().contains(QStringLiteral("Design")));
    EXPECT_TRUE(Tabs().contains(QStringLiteral("3D Model")));
    EXPECT_FALSE(Button("extrudeButton")->isHidden());
    EXPECT_TRUE(Button("loftButton")->isHidden());
    EXPECT_FALSE(Button("workspaceButton")->isHidden());
    Presets().Choose(shell::Trade::General, shell::Level::Advanced);
    EXPECT_FALSE(Button("loftButton")->isHidden());
    EXPECT_TRUE(Button("zebraButton")->isHidden());
    Presets().Choose(shell::Trade::General, shell::Level::Expert);
    EXPECT_FALSE(Button("zebraButton")->isHidden());
}

TEST_F(DesktopPresetsTest, SimplePanelsKeepRareInputsBehindAButton) {
    const auto row = [](QDialog& panel, const char* name) { return panel.findChild<QWidget*>(QString::fromLatin1(name)); };
    Presets().Choose(shell::Trade::General, shell::Level::Simple);
    AddSketch(spark3d::tests::Drawing().Rect({0, 0}, {80, 40}));
    ClickAndUse(QStringLiteral("extrudeButton"), [&](QDialog& panel) {
        ASSERT_NE(row(panel, "moreOptions"), nullptr);
        EXPECT_TRUE(row(panel, "taper")->isHidden());
        EXPECT_FALSE(row(panel, "distance")->isHidden());
        // What the panel shows and hides by itself stays right after the inputs have come back.
        panel.findChild<QPushButton*>(QStringLiteral("moreOptions"))->click();
        EXPECT_FALSE(row(panel, "taper")->isHidden());
        EXPECT_TRUE(row(panel, "moreOptions")->isHidden());
        const bool thin = panel.findChild<QCheckBox*>(QStringLiteral("thinWall"))->isChecked();
        EXPECT_EQ(row(panel, "thickness")->isHidden(), !thin);
        Accept(panel, {{"distance", 12}});
    });
    EXPECT_NEAR(session.GetBodyVolume(LastBody()).value, 80 * 40 * 12, 1.0e-3);

    Presets().Choose(shell::Trade::General, shell::Level::Expert);
    AddSketch(spark3d::tests::Drawing().Rect({0, 0}, {80, 40}));
    ClickAndUse(QStringLiteral("extrudeButton"), [&](QDialog& panel) {
        EXPECT_EQ(row(panel, "moreOptions"), nullptr);
        EXPECT_FALSE(row(panel, "taper")->isHidden());
        panel.reject();
    });
}
