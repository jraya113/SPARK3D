// The letters that start commands, the window that changes them, the options and the settings of a document.
#include "alias_box.hpp"
#include "app_options.hpp"
#include "command_catalog.hpp"
#include "desktop_test_fixture.hpp"
#include "settings.hpp"
#include "spark3d/document/length_unit.hpp"
#include "theme.hpp"

#include <QDialogButtonBox>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QSettings>
#include <QTabWidget>

namespace {

using namespace spark3d::ui::desktop;

CommandCatalog SmallCatalog() {
    CommandCatalog catalog;
    catalog.Add({"model.chamfer", "Chamfer", "3D Model", {}, CommandPlace::Model, "CH"});
    catalog.Add({"asm.align", "Constrain", "Assemble", {}, CommandPlace::Assembly, "C"});
    catalog.Add({"sketch.circle", "Circle", "Sketch", {}, CommandPlace::Sketch, "C"});
    catalog.Add({"model.pattern_circ", "Circular Pattern", "3D Model", {}, CommandPlace::Model, "CP"});
    catalog.Add({"file.save", "Save", "File", {}, CommandPlace::Everywhere, "Ctrl+S"});
    return catalog;
}

TEST(CommandCatalogTest, WritesKeysTheSameWay) {
    EXPECT_EQ(NormalKeys("ch"), "CH");
    EXPECT_EQ(NormalKeys("rec3"), "REC3");
    EXPECT_EQ(NormalKeys("ctrl+shift+l"), "Ctrl+Shift+L");
    EXPECT_EQ(NormalKeys("]"), "]");
    EXPECT_TRUE(NormalKeys("").isEmpty());
    EXPECT_TRUE(IsAlias("CH"));
    EXPECT_FALSE(IsAlias("Ctrl+S"));
    EXPECT_FALSE(CommandCatalog::ProblemOf("Esc").isEmpty());
    EXPECT_FALSE(CommandCatalog::ProblemOf("F4").isEmpty());
    EXPECT_FALSE(CommandCatalog::ProblemOf("Ctrl+C").isEmpty());
    EXPECT_TRUE(CommandCatalog::ProblemOf("Ctrl+K").isEmpty());
}

TEST(CommandCatalogTest, FindsWhatBeginsWithTheLetters) {
    const auto catalog = SmallCatalog();
    const auto all = catalog.Matching("c", [](CommandPlace) { return true; });
    ASSERT_EQ(all.size(), 4u);
    EXPECT_EQ(catalog.KeysOf(all[0]->id), "C") << "the exact ones come first";
    EXPECT_EQ(catalog.KeysOf(all[1]->id), "C");
    const auto model = catalog.Matching("CH", [](CommandPlace place) { return place == CommandPlace::Model; });
    ASSERT_EQ(model.size(), 1u);
    EXPECT_EQ(model.front()->id, "model.chamfer");
    EXPECT_EQ(catalog.FirstLetters(), QStringList{"C"});
}

TEST(CommandCatalogTest, KeepsOnlyWhatDiffersFromTheStandard) {
    auto catalog = SmallCatalog();
    catalog.SetKeys("model.chamfer", "K");
    EXPECT_EQ(catalog.KeysOf("model.chamfer"), "K");
    catalog.SetKeys("model.chamfer", "CH");
    EXPECT_TRUE(catalog.Changes().keys.empty());
    // A letter may mean one thing in a sketch and another in the model.
    EXPECT_TRUE(catalog.Clashes("model.chamfer", "Ctrl+K").empty());
    EXPECT_EQ(catalog.Clashes("model.chamfer", "CP").size(), 1u);
    EXPECT_TRUE(catalog.Clashes("sketch.circle", "CP").empty());
    EXPECT_EQ(catalog.Clashes("sketch.circle", "Ctrl+S").size(), 1u);
}

TEST(CommandCatalogTest, ChangesSurviveAFile) {
    Customization changes;
    changes.keys["model.chamfer"] = "K";
    changes.keys["model.loft"] = "";
    changes.ribbon = {"model.chamfer", "boxButton"};
    changes.ribbonTab = "Inspect";
    changes.menus["face"] = {"model.hole", "", "", "", "", "", "", "edit.undo"};
    const auto read = CustomizationFrom(ToJson(changes));
    ASSERT_TRUE(read);
    EXPECT_EQ(*read, changes);
    EXPECT_FALSE(CustomizationFrom("not a file"));
    EXPECT_FALSE(CustomizationFrom("[1, 2]"));
}

/// Comes before the window, so that it finds and leaves nothing in the settings of the computer.
struct SettingsOfItsOwn {
    SettingsOfItsOwn() { QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, folder.path()); }
    QTemporaryDir folder;
};

class DesktopKeysTest : private SettingsOfItsOwn, public DesktopWorkspaceTest {
protected:
    DesktopKeysTest() {
        workspace.resize(1360, 800);
        workspace.show();
        workspace.activateWindow();
        QApplication::processEvents();
    }

    [[nodiscard]] AliasBox* Box() { return workspace.findChild<AliasBox*>(QStringLiteral("aliasBox")); }
    [[nodiscard]] QLineEdit* Typed() { return workspace.findChild<QLineEdit*>(QStringLiteral("aliasInput")); }

    /// The window may have lost the keyboard to a dialog.
    void Activate() {
        if (Box()->isHidden()) {
            workspace.activateWindow();
            ASSERT_TRUE(QTest::qWaitForWindowActive(&workspace));
        }
    }
    /// Types the letters one after the other, as a person does.
    void Type(const QString& letters) {
        Activate();
        for (const auto letter : letters) {
            const auto key = static_cast<Qt::Key>(letter.unicode());
            if (Box()->isHidden()) {
                QTest::keyClick(&workspace, key);
            } else {
                QTest::keyClicks(Typed(), QString(letter));
            }
        }
        QApplication::processEvents();
    }

    /// Runs `start` and gives the title of the panel or window that it opens, which is closed again.
    QString Opens(const std::function<void()>& start) {
        QString opened;
        QTimer::singleShot(0, &workspace, [&]() {
            if (auto* dialog = OpenDialog()) {
                opened = dialog->windowTitle();
                dialog->reject();
            }
        });
        start();
        QApplication::processEvents();
        return opened;
    }

    /// Opens a window of the program and hands it to `use`, which has to close it.
    template <typename Use>
    void InWindow(const char* button, const Use& use) {
        ClickAndUse(QString::fromLatin1(button), [&](QDialog& window) { use(window); });
    }
    static void Press(QDialog& window, const char* name) {
        auto* button = window.findChild<QPushButton*>(QString::fromLatin1(name));
        ASSERT_NE(button, nullptr) << name;
        ASSERT_TRUE(button->isEnabled()) << name;
        button->click();
    }
    static void ChooseKeyCommand(QDialog& window, const char* label) {
        auto* table = window.findChild<QTableWidget*>(QStringLiteral("keyTable"));
        window.findChild<QLineEdit*>(QStringLiteral("keySearch"))->setText(QString::fromLatin1(label));
        for (int row = 0; row < table->rowCount(); ++row) {
            if (table->item(row, 1)->text() == QLatin1String(label)) {
                table->setCurrentCell(row, 0);
                return;
            }
        }
        ADD_FAILURE() << label << " is not in the list";
    }
};

TEST_F(DesktopKeysTest, LettersStartCommands) {
    AddBox(20, 20, 20);
    EXPECT_EQ(Opens([this]() { Type("CH"); }), QStringLiteral("Chamfer")) << status;
    EXPECT_TRUE(Box()->isHidden());
    EXPECT_EQ(Opens([this]() { Type("SH"); }), QStringLiteral("Shell")) << status;
    EXPECT_EQ(Opens([this]() { Type("H"); }), QStringLiteral("Hole")) << status;
    Activate();
    EXPECT_EQ(Opens([this]() { QTest::keyClick(&workspace, Qt::Key_P, Qt::ControlModifier); }), QStringLiteral("Parameters"));
}

TEST_F(DesktopKeysTest, TheBoxListsWhatFits) {
    AddBox(20, 20, 20);
    Type("C");
    ASSERT_FALSE(Box()->isHidden());
    auto* list = workspace.findChild<QListWidget*>(QStringLiteral("aliasList"));
    QStringList rows;
    for (int i = 0; i < list->count(); ++i) {
        rows << list->item(i)->text();
    }
    EXPECT_EQ(rows.size(), 3) << rows.join(", ").toStdString();
    EXPECT_FALSE(rows.filter("Chamfer").isEmpty());
    EXPECT_TRUE(rows.filter("Constrain").isEmpty()) << "there is no part to constrain";
    // Enter takes the marked one.
    list->setCurrentRow(static_cast<int>(rows.indexOf(rows.filter("Chamfer").front())));
    EXPECT_EQ(Opens([this]() { QTest::keyClick(Typed(), Qt::Key_Return); }), QStringLiteral("Chamfer"));

    Type("C");
    QTest::keyClick(Typed(), Qt::Key_Escape);
    EXPECT_TRUE(Box()->isHidden());
    Type("SQ");
    EXPECT_NE(status.find("No command"), std::string::npos) << status;
    QTest::keyClick(Typed(), Qt::Key_Escape);
}

TEST_F(DesktopKeysTest, AnExactMatchStartsAfterAPause) {
    AddBox(20, 20, 20);
    Type("R"); // Revolve, but also the rectangular pattern
    ASSERT_FALSE(Box()->isHidden());
    EXPECT_TRUE(QTest::qWaitFor([this]() { return Box()->isHidden(); }, 3000));
    if (auto* panel = OpenPanel()) {
        panel->reject();
    }
}

TEST_F(DesktopKeysTest, OwnKeysWorkAtOnceAndAreKept) {
    AddBox(20, 20, 20);
    InWindow("shortcutsButton", [](QDialog& window) {
        EXPECT_EQ(window.findChild<QTabWidget*>(QStringLiteral("customizePages"))->currentIndex(), 1);
        ChooseKeyCommand(window, "Shell");
        auto* edit = window.findChild<QLineEdit*>(QStringLiteral("keyEdit"));
        QTest::keyClick(edit, Qt::Key_H);
        EXPECT_TRUE(window.findChild<QLabel*>(QStringLiteral("keyNote"))->text().contains("Hole")) << "it has the letter now";
        edit->clear();
        QTest::keyClick(edit, Qt::Key_K, Qt::ControlModifier);
        EXPECT_EQ(edit->text(), "Ctrl+K");
        QTest::keyClick(edit, Qt::Key_Return);
        ChooseKeyCommand(window, "Chamfer");
        QTest::keyClick(edit, Qt::Key_K);
        QTest::keyClick(edit, Qt::Key_Return);
        window.reject();
    });
    Activate();
    EXPECT_EQ(Opens([this]() { QTest::keyClick(&workspace, Qt::Key_K, Qt::ControlModifier); }), QStringLiteral("Shell"));
    EXPECT_EQ(Opens([this]() { Type("K"); }), QStringLiteral("Chamfer"));
    EXPECT_TRUE(workspace.findChild<QToolButton*>(QStringLiteral("shellButton"))->toolTip().contains("Ctrl+K"));

    const auto stored = CustomizationFrom(Settings().value(QStringLiteral("customization")).toByteArray());
    ASSERT_TRUE(stored);
    EXPECT_EQ(stored->keys.at("model.shell"), "Ctrl+K");
}

TEST_F(DesktopKeysTest, OwnCommandsFormAPanel) {
    AddBox(20, 20, 20);
    InWindow("customizeButton", [](QDialog& window) {
        window.findChild<QLineEdit*>(QStringLiteral("ribbonCommandSearch"))->setText("Chamfer");
        window.findChild<QListWidget*>(QStringLiteral("ribbonCommandList"))->setCurrentRow(0);
        Press(window, "addToRibbon");
        window.reject();
    });
    auto* own = workspace.findChild<QToolButton*>(QStringLiteral("own.model.chamfer"));
    ASSERT_NE(own, nullptr);
    EXPECT_EQ(Opens([own]() { own->click(); }), QStringLiteral("Chamfer"));
    InWindow("customizeButton", [](QDialog& window) {
        window.findChild<QListWidget*>(QStringLiteral("ownPanelList"))->setCurrentRow(0);
        Press(window, "removeFromRibbon");
        window.reject();
    });
    QApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    EXPECT_EQ(workspace.findChild<QToolButton*>(QStringLiteral("own.model.chamfer")), nullptr);
}

TEST_F(DesktopKeysTest, ALongRequestLeavesTheFieldsInThePanel) {
    AddBox(20, 20, 20);
    ClickAndUse(QStringLiteral("chamferButton"), [](QDialog& panel) {
        QTest::qWait(50);
        for (const auto* field : panel.findChildren<QDoubleSpinBox*>()) {
            if (field->isVisible()) {
                EXPECT_LE(field->mapTo(&panel, QPoint(field->width(), 0)).x(), panel.width()) << field->objectName().toStdString();
            }
        }
        panel.reject();
    });
}

TEST_F(DesktopKeysTest, OptionsApplyAndAreKept) {
    InWindow("optionsButton", [this](QDialog& window) {
        window.findChild<QComboBox*>(QStringLiteral("theme"))->setCurrentIndex(2);
        window.findChild<QCheckBox*>(QStringLiteral("showCube"))->setChecked(false);
        window.findChild<QSpinBox*>(QStringLiteral("recentFiles"))->setValue(3);
        window.findChild<QDoubleSpinBox*>(QStringLiteral("selectOtherPause"))->setValue(0.0);
        window.findChild<QComboBox*>(QStringLiteral("units"))->setCurrentIndex(1);
        window.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Apply)->click();
        EXPECT_FALSE(workspace.findChild<QToolButton*>(QStringLiteral("viewCubeButton"))->isChecked()) << "Apply shows it at once";
        window.accept();
    });
    const auto kept = LoadAppOptions();
    EXPECT_EQ(kept.theme, ThemeName::Blueprint);
    EXPECT_FALSE(kept.view.showCube);
    EXPECT_EQ(kept.recentFiles, 3);
    EXPECT_EQ(kept.selectOtherPause, 0);
    EXPECT_TRUE(kept.inches);

    InWindow("optionsButton", [](QDialog& window) {
        window.findChild<QComboBox*>(QStringLiteral("theme"))->setCurrentIndex(0);
        window.reject();
    });
    EXPECT_EQ(LoadAppOptions().theme, ThemeName::Blueprint) << "Cancel changes nothing";
}

TEST_F(DesktopKeysTest, DocumentSettingsChangeThisDocument) {
    ClickAndUse(QStringLiteral("documentSettingsButton"), [](QDialog& panel) {
        panel.findChild<QComboBox*>(QStringLiteral("unit"))->setCurrentIndex(1);
        panel.findChild<QComboBox*>(QStringLiteral("material"))->setCurrentIndex(1);
        panel.accept();
    });
    EXPECT_EQ(spark3d::document::UnitOf(session), spark3d::document::LengthUnit::Inch) << status;
    EXPECT_EQ(workspace.findChild<QComboBox*>(QStringLiteral("materialChoice"))->currentIndex(), 1);
    EXPECT_FALSE(LoadAppOptions().inches) << "new documents keep their unit";
}

} // namespace
