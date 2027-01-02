// The panel of Annotate by Rules, and the table of the rules.
#include "desktop_test_fixture.hpp"

#include "annotation_rule_store.hpp"
#include "annotation_rules_dialog.hpp"
#include "spark3d/mbd/annotations.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QTableWidget>
#include <QTemporaryDir>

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
    AnnotationRulesDialog dialog(builtIn.name, nullptr);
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
        AnnotationRulesDialog dialog(own.name, nullptr);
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
    AnnotationRulesDialog dialog(own.name, nullptr);
    In<QPushButton>(dialog, "deleteRules")->click();
    EXPECT_EQ(dialog.Name(), mbd::BuiltInRules()[0].name);
    dialog.accept();
    EXPECT_EQ(KnownRules().size(), 2U);
}

} // namespace
