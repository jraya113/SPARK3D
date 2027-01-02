// The panel of Annotate by Rules, and the table of the rules.
#include "desktop_test_fixture.hpp"

#include "annotation_rule_store.hpp"
#include "annotation_rules_dialog.hpp"
#include "browser_rows.hpp"
#include "file_dialogs.hpp"
#include "spark3d/document/table_file.hpp"
#include "spark3d/mbd/annotations.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QElapsedTimer>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>

#include <algorithm>
#include <functional>

namespace {

using namespace spark3d;
using namespace spark3d::ui::desktop;

class DesktopAnnotationRulesTest : public DesktopWorkspaceTest {
protected:
    /// Settings of their own, so that the rules of whoever runs the tests stay as they are.
    DesktopAnnotationRulesTest() {
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
        body = AddBox(60, 40, 20);
    }

    mbd::AnnotationSet Set() const { return mbd::Parse(session.Record(mbd::kAnnotationsRecord)).value; }

    template <typename Widget>
    static Widget* In(QWidget& window, const char* name) {
        auto* found = window.findChild<Widget*>(QString::fromLatin1(name));
        EXPECT_NE(found, nullptr) << name;
        return found;
    }
    template <typename Widget>
    static Widget* Cell(AnnotationRulesDialog& dialog, int row, int column) {
        return qobject_cast<Widget*>(In<QTableWidget>(dialog, "rulesTable")->cellWidget(row, column));
    }
    /// Answers the question for a name, which opens when the copy button is clicked.
    static void CopyAs(AnnotationRulesDialog& dialog, const QString& name) {
        QTimer::singleShot(0, &dialog, [&dialog, name]() {
            auto* question = dialog.findChild<QInputDialog*>();
            ASSERT_NE(question, nullptr);
            question->setTextValue(name);
            question->accept();
        });
        In<QPushButton>(dialog, "copyRules")->click();
    }

    /// Names the file in the window that the button opens.
    static void PickFile(AnnotationRulesDialog& dialog, const QString& file, const char* button) {
        QTimer::singleShot(0, &dialog, [file]() {
            auto* window = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
            ASSERT_NE(window, nullptr);
            if (file.endsWith(QStringLiteral(".xlsx")) && window->acceptMode() == QFileDialog::AcceptSave) {
                window->selectNameFilter(window->nameFilters().last());
            }
            NameFile(*window, file);
            static_cast<QDialog*>(window)->accept();
        });
        In<QPushButton>(dialog, button)->click();
    }

    QTemporaryDir settings;
    std::string body;
};

TEST_F(DesktopAnnotationRulesTest, AnnotatesAPartAndRemembersTheRules) {
    const auto iso = QString::fromStdString(mbd::BuiltInRules()[1].name);
    ClickAndUse(QStringLiteral("annotateByRulesButton"), [&](QDialog& panel) {
        auto* names = In<QComboBox>(panel, "rules");
        names->setCurrentIndex(names->findText(iso));
        auto* list = In<QListWidget>(panel, "suggestions");
        ASSERT_GE(list->count(), 9) << "Three datums, three sizes, and the tolerances of the datums";
        EXPECT_TRUE(list->item(list->count() - 1)->text().contains(QStringLiteral("Rule "))) << list->item(list->count() - 1)->text().toStdString();
        list->item(list->count() - 1)->setCheckState(Qt::Unchecked);
        if (const auto to = qEnvironmentVariable("SPARK3D_KEEP_PICTURES"); !to.isEmpty()) {
            panel.grab().save(to + QStringLiteral("/annotate-by-rules.png"));
        }
        Accept(panel);
    });
    const auto set = Set();
    EXPECT_GE(set.items.size(), 8U) << Error();
    EXPECT_EQ(set.standard, drawing::DimensionStandard::Iso);
    EXPECT_EQ(set.general, mbd::GeneralTolerance::Medium);
    EXPECT_EQ(set.rules, iso.toStdString());

    // Only what was left out is missing. Without it and the settings, nothing changes.
    ClickAndUse(QStringLiteral("annotateByRulesButton"), [&](QDialog& panel) {
        EXPECT_EQ(In<QComboBox>(panel, "rules")->currentText(), iso);
        auto* list = In<QListWidget>(panel, "suggestions");
        ASSERT_EQ(list->count(), 1);
        list->item(0)->setCheckState(Qt::Unchecked);
        Accept(panel);
    });
    EXPECT_EQ(mbd::Serialize(Set()), mbd::Serialize(set));
}

TEST_F(DesktopAnnotationRulesTest, ListsWhatChangedAndKeepsWhatIsWrittenByHand) {
    mbd::RuleSet own;
    own.name = "Our parts";
    own.rules = {{mbd::RuleTarget::FirstDatum, 0.0, 0.0, mbd::RuleWrites::Form, "0.2"}, {mbd::RuleTarget::OppositeFace, 0.0, 0.0, mbd::RuleWrites::Direction, "0.3"}};
    RememberRules(own);
    const auto run = [&](const std::function<void(QDialog&, QListWidget&)>& look) {
        ClickAndUse(QStringLiteral("annotateByRulesButton"), [&](QDialog& panel) {
            auto* names = In<QComboBox>(panel, "rules");
            names->setCurrentIndex(names->findText(QStringLiteral("Our parts")));
            look(panel, *In<QListWidget>(panel, "suggestions"));
            Accept(panel);
        });
    };
    run([](QDialog&, QListWidget&) {});
    const auto first = Set();
    ASSERT_EQ(first.items.size(), 5U) << "Three datums and two tolerances. " << Error();

    // One is edited in its panel.
    const auto flat = std::find_if(first.items.begin(), first.items.end(), [](const auto& item) { return item.byRule.starts_with("Rule 1"); });
    ASSERT_NE(flat, first.items.end());
    QTreeWidgetItem* row = nullptr;
    for (auto* tree : workspace.findChildren<QTreeWidget*>()) {
        for (QTreeWidgetItemIterator it(tree); *it; ++it) {
            row = (*it)->data(0, kRoleAnnotation).toInt() == flat->id ? *it : row;
        }
    }
    ASSERT_NE(row, nullptr);
    emit row->treeWidget()->itemDoubleClicked(row, 0); // Opens the panel when the events are next handled
    bool isEdited = false;
    QTimer::singleShot(50, &workspace, [&]() {
        auto* panel = OpenDialog();
        ASSERT_NE(panel, nullptr);
        In<QLineEdit>(*panel, "value")->setText(QStringLiteral("0.01"));
        Accept(*panel);
        isEdited = true;
    });
    for (QElapsedTimer waited; !isEdited;) {
        waited.isValid() ? void() : waited.start();
        ASSERT_LT(waited.elapsed(), 10000);
        QApplication::processEvents(QEventLoop::AllEvents, 50);
    }
    ASSERT_NE(Set().Find(flat->id), nullptr);
    EXPECT_TRUE(Set().Find(flat->id)->byRule.empty()) << Error();

    own.rules[0].value = "0.1";
    own.rules[1].value = "0.5";
    RememberRules(own);
    run([](QDialog&, QListWidget& list) {
        ASSERT_EQ(list.count(), 2);
        EXPECT_TRUE(list.item(0)->text().startsWith(QStringLiteral("Change: "))) << list.item(0)->text().toStdString();
        EXPECT_TRUE(list.item(0)->text().contains(QStringLiteral("0.3"))) << "The old value";
        EXPECT_EQ(list.item(0)->checkState(), Qt::Checked);
        EXPECT_TRUE(list.item(1)->text().startsWith(QStringLiteral("Written by hand: "))) << list.item(1)->text().toStdString();
        EXPECT_EQ(list.item(1)->checkState(), Qt::Unchecked);
        if (const auto to = qEnvironmentVariable("SPARK3D_KEEP_PICTURES"); !to.isEmpty()) {
            list.resize(520, 150);
            list.grab().save(to + QStringLiteral("/update-by-rules.png"));
        }
    });
    const auto second = Set();
    ASSERT_EQ(second.items.size(), 5U);
    const auto valueOf = [&](int id) { return std::get<drawing::GeometricTolerance>(std::get<drawing::Sign>(second.Find(id)->content)).value; };
    EXPECT_EQ(valueOf(flat->id), "0.01");
    for (const auto& item : first.items) {
        if (item.byRule.starts_with("Rule 2")) {
            EXPECT_EQ(valueOf(item.id), "0.5");
        }
    }
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_EQ(mbd::Serialize(Set()).find("\"0.5\""), std::string::npos) << "All of it is one step";
}

TEST_F(DesktopAnnotationRulesTest, LeavesTheSettingsOfTheDocument) {
    ClickAndUse(QStringLiteral("annotateByRulesButton"), [&](QDialog& panel) {
        In<QComboBox>(panel, "rules")->setCurrentIndex(1);
        In<QCheckBox>(panel, "rulesSettings")->setChecked(false);
        Accept(panel);
    });
    EXPECT_FALSE(Set().items.empty());
    EXPECT_EQ(Set().standard, drawing::DimensionStandard::Asme);
    EXPECT_EQ(Set().general, mbd::GeneralTolerance::None);
    EXPECT_TRUE(Set().notes.empty());
}

TEST_F(DesktopAnnotationRulesTest, SetsOfTheProgramCanOnlyBeCopied) {
    const auto& builtIn = mbd::BuiltInRules()[0];
    AnnotationRulesDialog dialog(builtIn.name, {}, nullptr);
    auto* table = In<QTableWidget>(dialog, "rulesTable");
    ASSERT_EQ(table->rowCount(), static_cast<int>(builtIn.rules.size()));
    EXPECT_FALSE(Cell<QComboBox>(dialog, 0, 0)->isEnabled());
    EXPECT_FALSE(In<QPushButton>(dialog, "deleteRules")->isEnabled());

    CopyAs(dialog, QString::fromStdString(mbd::BuiltInRules()[1].name));
    EXPECT_EQ(dialog.Name(), builtIn.name) << "That name is taken";
    EXPECT_FALSE(In<QLabel>(dialog, "rulesMessage")->text().isEmpty());

    CopyAs(dialog, QStringLiteral("Our parts"));
    EXPECT_EQ(dialog.Name(), "Our parts");
    EXPECT_TRUE(Cell<QComboBox>(dialog, 0, 0)->isEnabled());
    EXPECT_EQ(KnownRules().size(), 2U) << "Nothing is kept before OK";
    if (const auto to = qEnvironmentVariable("SPARK3D_KEEP_PICTURES"); !to.isEmpty()) {
        dialog.grab().save(to + QStringLiteral("/annotation-rules.png"));
    }
    dialog.accept();
    const auto known = KnownRules();
    ASSERT_EQ(known.size(), 3U);
    EXPECT_EQ(known[2].rules, builtIn.rules) << "The table changes nothing by itself";
    EXPECT_EQ(known[2].byDecimals, builtIn.byDecimals);
    EXPECT_EQ(known[2].notes, builtIn.notes);
}

TEST_F(DesktopAnnotationRulesTest, TableChangesRulesAndRefusesMistakes) {
    mbd::RuleSet own;
    own.name = "Our parts";
    own.rules = {{mbd::RuleTarget::Holes, 0.0, 0.0, mbd::RuleWrites::HoleCallout, "H7"}, {mbd::RuleTarget::Shafts, 0.0, 0.0, mbd::RuleWrites::Size, "h6"}};
    RememberRules(own);
    {
        AnnotationRulesDialog dialog(own.name, {}, nullptr);
        auto* table = In<QTableWidget>(dialog, "rulesTable");
        ASSERT_EQ(table->rowCount(), 2);
        table->selectRow(1);
        In<QPushButton>(dialog, "ruleUp")->click();
        EXPECT_EQ(table->currentRow(), 0);
        In<QPushButton>(dialog, "addRule")->click();
        ASSERT_EQ(table->rowCount(), 3);
        // A shaft has no position, so another kind takes its place.
        Cell<QComboBox>(dialog, 1, 0)->setCurrentIndex(static_cast<int>(mbd::RuleTarget::OppositeFace));
        EXPECT_EQ(Cell<QComboBox>(dialog, 1, 3)->currentData().toInt(), static_cast<int>(mbd::RuleWrites::Direction));
        Cell<QDoubleSpinBox>(dialog, 1, 1)->setValue(50.0);
        Cell<QComboBox>(dialog, 1, 4)->setEditText(QStringLiteral("much"));
        dialog.accept();
        EXPECT_EQ(dialog.result(), 0);
        EXPECT_TRUE(In<QLabel>(dialog, "rulesMessage")->text().startsWith(QStringLiteral("Rule 2"))) << In<QLabel>(dialog, "rulesMessage")->text().toStdString();
        In<QComboBox>(dialog, "rulesName")->setCurrentIndex(0);
        EXPECT_EQ(dialog.Name(), own.name) << "It stays until the mistake is gone";
        EXPECT_EQ(In<QComboBox>(dialog, "rulesName")->currentText(), QStringLiteral("Our parts"));
        Cell<QComboBox>(dialog, 1, 4)->setEditText(QStringLiteral("0.02"));
        dialog.accept();
        EXPECT_EQ(dialog.result(), static_cast<int>(QDialog::Accepted));
    }
    const std::vector<mbd::AnnotationRule> expected{own.rules[1], {mbd::RuleTarget::OppositeFace, 50.0, 0.0, mbd::RuleWrites::Direction, "0.02"}, own.rules[0]};
    ASSERT_EQ(KnownRules().size(), 3U);
    EXPECT_EQ(KnownRules()[2].rules, expected);

    // The panel has them, and deleting them leaves those of the program.
    ClickAndUse(QStringLiteral("annotateByRulesButton"), [&](QDialog& panel) {
        EXPECT_GE(In<QComboBox>(panel, "rules")->findText(QStringLiteral("Our parts")), 0);
        panel.reject();
    });
    AnnotationRulesDialog dialog(own.name, {}, nullptr);
    In<QPushButton>(dialog, "deleteRules")->click();
    EXPECT_EQ(dialog.Name(), mbd::BuiltInRules()[0].name);
    dialog.accept();
    EXPECT_EQ(KnownRules().size(), 2U);
}

TEST_F(DesktopAnnotationRulesTest, TellsWhenTheRulesHaveChanged) {
    mbd::RuleSet own;
    own.name = "Our parts";
    own.rules = {{mbd::RuleTarget::FirstDatum, 0.0, 0.0, mbd::RuleWrites::Form, "0.2"}};
    RememberRules(own);
    const auto use = [&](const std::function<void(QDialog&)>& look) {
        ClickAndUse(QStringLiteral("annotateByRulesButton"), [&](QDialog& panel) {
            auto* names = In<QComboBox>(panel, "rules");
            names->setCurrentIndex(names->findText(QStringLiteral("Our parts")));
            look(panel);
            Accept(panel);
        });
    };
    use([](QDialog&) {});
    EXPECT_EQ(Set().rulesVersion, mbd::VersionOf(own)) << Error();
    EXPECT_TRUE(NewsOfRules(Set()).isEmpty());
    own.rules.push_back({mbd::RuleTarget::Holes, 0.0, 0.0, mbd::RuleWrites::Position, "0.1"}); // The part has no hole.
    RememberRules(own);
    EXPECT_TRUE(NewsOfRules(Set()).contains(QStringLiteral("have changed")));
    use([](QDialog& panel) { In<QCheckBox>(panel, "rulesSettings")->setChecked(false); });
    EXPECT_TRUE(NewsOfRules(Set()).isEmpty()) << "It has all that they ask for";
    ForgetRules(own.name);
    EXPECT_TRUE(NewsOfRules(Set()).contains(QStringLiteral("not on this computer")));
}

TEST_F(DesktopAnnotationRulesTest, CompanyRulesComeBeforeOwnOnes) {
    mbd::RuleSet own;
    own.name = "Our parts";
    own.rules = {{mbd::RuleTarget::Holes, 0.0, 0.0, mbd::RuleWrites::HoleCallout, "H7"}};
    auto same = own;
    same.name = "Castings";
    RememberRules(own);
    RememberRules(same);
    auto company = own;
    company.rules[0].value = "H13";
    KeepCompanyRules(QStringLiteral("Workshop"), {mbd::Serialize(company), mbd::Serialize(same), "from a newer version"});
    const auto known = KnownRules();
    ASSERT_EQ(known.size(), 5U);
    EXPECT_EQ(known[2], same);
    EXPECT_EQ(known[3], company);
    EXPECT_EQ(known[4].name, "Our parts, own") << "Nothing of the user's gets lost";
    EXPECT_EQ(known[4].rules, own.rules);

    AnnotationRulesDialog reader("Our parts", {}, nullptr);
    EXPECT_FALSE(Cell<QComboBox>(reader, 0, 0)->isEnabled()) << "Only administrators change them";
    EXPECT_TRUE(In<QLabel>(reader, "rulesAbout")->text().contains(QStringLiteral("Workshop")));
    CopyAs(reader, QStringLiteral("Mine"));
    EXPECT_TRUE(Cell<QComboBox>(reader, 0, 0)->isEnabled());

    // An administrator shares another one and takes one back.
    std::vector<mbd::RuleSet> sent;
    bool isRefused = true;
    RuleSharing sharing{true, QStringLiteral("Workshop"), [&](const auto& before, const auto& after) {
                            using Out = kernel::Result<std::vector<std::string>>;
                            EXPECT_EQ(before.size(), 2U);
                            sent = after;
                            std::vector<std::string> texts;
                            for (const auto& each : after) {
                                texts.push_back(mbd::Serialize(each));
                            }
                            return isRefused ? Out::Failure("No connection") : Out::Success(std::move(texts));
                        }};
    AnnotationRulesDialog dialog("Our parts, own", sharing, nullptr);
    In<QCheckBox>(dialog, "shareRules")->click();
    In<QComboBox>(dialog, "rulesName")->setCurrentText(QStringLiteral("Castings"));
    ASSERT_EQ(dialog.Name(), "Castings");
    EXPECT_TRUE(In<QCheckBox>(dialog, "shareRules")->isChecked());
    In<QCheckBox>(dialog, "shareRules")->click();
    if (const auto to = qEnvironmentVariable("SPARK3D_KEEP_PICTURES"); !to.isEmpty()) {
        dialog.grab().save(to + QStringLiteral("/share-rules.png"));
    }
    dialog.accept();
    EXPECT_EQ(dialog.result(), 0) << "It stays open";
    EXPECT_EQ(In<QLabel>(dialog, "rulesMessage")->text(), QStringLiteral("No connection"));
    EXPECT_EQ(CompanyRules().size(), 2U);
    isRefused = false;
    dialog.accept();
    EXPECT_EQ(dialog.result(), static_cast<int>(QDialog::Accepted));
    ASSERT_EQ(sent.size(), 2U);
    EXPECT_EQ(sent[0].name, "Our parts");
    EXPECT_EQ(sent[1].name, "Our parts, own");
    EXPECT_EQ(CompanyRules(), sent);
    EXPECT_EQ(KnownRules().size(), 5U) << "Castings are the user's own again";
}

TEST_F(DesktopAnnotationRulesTest, RulesGoIntoFilesAndBack) {
    mbd::RuleSet own;
    own.name = "Our parts";
    own.rules = {{mbd::RuleTarget::Holes, 3.0, 10.0, mbd::RuleWrites::HoleCallout, "+0.2/0"}, {mbd::RuleTarget::Holes, 0.0, 0.0, mbd::RuleWrites::Position, "0.1"}};
    RememberRules(own);
    for (const char* name : {"rules.json", "rules.xlsx"}) {
        if (QString::fromLatin1(name).endsWith(QStringLiteral(".xlsx")) && !document::CanWriteExcel()) {
            continue;
        }
        const QString file = settings.filePath(QString::fromLatin1(name));
        {
            AnnotationRulesDialog dialog(own.name, {}, nullptr);
            PickFile(dialog, file, "saveRules");
            EXPECT_EQ(In<QLabel>(dialog, "rulesMessage")->text().toStdString(), "Saved the rules.");
        }
        ASSERT_TRUE(QFile::exists(file));
        ForgetRules(own.name);
        AnnotationRulesDialog dialog(mbd::BuiltInRules()[0].name, {}, nullptr);
        PickFile(dialog, file, "openRules");
        EXPECT_EQ(dialog.Name(), own.name) << In<QLabel>(dialog, "rulesMessage")->text().toStdString();
        dialog.accept();
        ASSERT_EQ(KnownRules().size(), 3U);
        EXPECT_EQ(KnownRules()[2], own) << name;
    }
    const QString bad = settings.filePath(QStringLiteral("bad.csv"));
    QFile text(bad);
    ASSERT_TRUE(text.open(QIODevice::WriteOnly));
    text.write("Annotation rules,Bad\nFor,More than,Up to,Write,Value\nCorners,,,Size,\n");
    text.close();
    AnnotationRulesDialog dialog(own.name, {}, nullptr);
    PickFile(dialog, bad, "openRules");
    EXPECT_TRUE(In<QLabel>(dialog, "rulesMessage")->text().startsWith(QStringLiteral("Row 3:"))) << In<QLabel>(dialog, "rulesMessage")->text().toStdString();
    EXPECT_EQ(dialog.Name(), own.name);
}

} // namespace
