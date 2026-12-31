// Items, the manufacturing list and Compare Versions of the Spark Vault tab.
#include "desktop_pdm_fixture.hpp"
#include "pdm_items.hpp"

#include <QComboBox>
#include <QCryptographicHash>
#include <QFile>
#include <QLabel>
#include <QLocale>
#include <QTabWidget>
#include <QTreeWidget>

#include <map>
#include <string>

namespace {

class DesktopPdmItemsTest : public DesktopPdmTest {
protected:
    static void Shoot(QDialog& dialog, const char* name) {
        if (const QString pictures = qEnvironmentVariable("SPARK3D_TEST_PICTURES"); !pictures.isEmpty()) {
            dialog.grab().save(pictures + QLatin1Char('/') + QString::fromLatin1(name) + QStringLiteral(".png"));
        }
    }
    pdm::Id Store(const std::string& path, const std::string& partNumber, const std::map<std::string, int>& counts = {}, pdm::Id file = 0) {
        const QByteArray text = QByteArray::fromStdString(path + std::to_string(++number));
        const std::string hash = QCryptographicHash::hash(text, QCryptographicHash::Sha256).toHex().toStdString();
        const auto upload = vault->IncomingFolder() / ("item" + std::to_string(number));
        QFile out(QString::fromStdU16String(upload.u16string()));
        EXPECT_TRUE(out.open(QIODevice::WriteOnly) && out.write(text) == text.size());
        out.close();
        vault->AcceptContent(upload, hash);
        pdm::CommitItem item;
        item.file = file;
        item.path = path;
        item.content = hash;
        item.isCounted = true;
        item.counts = counts;
        item.properties = {{pdm::kNumberProperty, partNumber}};
        for (const auto& [part, count] : counts) {
            item.uses.push_back(part);
        }
        if (!counts.empty()) {
            item.standardParts = {{"library:iso-4017?size=M8&length=30", 4}};
        }
        if (file != 0) {
            item.baseVersion = vault->Files({file}).front().version;
            vault->CheckOut(ben, {file}, "elsewhere");
        }
        return vault->CommitFiles(ben, {{item}, "Stored", false, "elsewhere"}).front();
    }
    static QPushButton* ButtonIn(QDialog& dialog, const char* name) { return dialog.findChild<QPushButton*>(QString::fromLatin1(name)); }
    static QTreeWidgetItem* Line(QTreeWidget* tree, const QString& name) {
        const auto found = tree->findItems(name, Qt::MatchStartsWith | Qt::MatchRecursive);
        return found.isEmpty() ? nullptr : found.front();
    }
    static void Choose(QTreeWidget* tree, const QString& name) {
        auto* line = Line(tree, name);
        ASSERT_TRUE(line) << name.toStdString();
        tree->clearSelection();
        line->setSelected(true);
    }
    /// Waits until the dialog has done its work on the vault.
    static void Wait(QDialog& dialog, const char* state) {
        const auto* label = dialog.findChild<QLabel*>(QString::fromLatin1(state));
        ASSERT_TRUE(QTest::qWaitFor([&]() { return !label->text().startsWith(QStringLiteral("Reading")); }, 20000)) << label->text().toStdString();
    }

    const pdm::Vault::User ben{"ben", pdm::Role::Editor};
    int number = 0;
};

TEST(PdmNumberTest, TakesAPointOrAComma) {
    using spark3d::ui::desktop::TypedNumber;
    EXPECT_EQ(TypedNumber(QStringLiteral(" 3.5 ")), 3.5);
    EXPECT_EQ(TypedNumber(QStringLiteral("3,5")), 3.5);
    EXPECT_FALSE(TypedNumber(QStringLiteral("1,000.50"))) << "one of them would be wrong";
    EXPECT_FALSE(TypedNumber(QStringLiteral("1,000,000")));
    EXPECT_FALSE(TypedNumber(QStringLiteral("3 EUR")));
}

TEST_F(DesktopPdmItemsTest, ItemsAreMadeChangedAndDeleted) {
    auto settings = vault->Settings();
    settings.numbers.pattern = "P-###";
    vault->ChangeSettings({"ada", pdm::Role::Administrator}, settings);
    vault->StoreItems(ben, {{.number = "0012", .description = "Paint", .cost = "2.5", .currency = "EUR", .notes = "Red"}});
    Connect();
    Next<QDialog>([&](QDialog& dialog) {
        ASSERT_EQ(dialog.objectName(), QStringLiteral("pdmItemsDialog"));
        auto* table = dialog.findChild<QTableWidget*>(QStringLiteral("pdmItems"));
        ASSERT_TRUE(QTest::qWaitFor([&]() { return table->rowCount() == 1; }, 20000));
        Next<QDialog>([](QDialog& item) {
            ASSERT_EQ(item.objectName(), QStringLiteral("pdmItemDialog"));
            Type(item, "pdmItemDescription", QStringLiteral("Glue"));
            EXPECT_EQ(item.findChild<QLineEdit*>(QStringLiteral("pdmItemCurrency"))->text(), QStringLiteral("EUR")) << "as the others";
            Type(item, "pdmItemCost", QStringLiteral("cheap"));
            item.accept();
            EXPECT_TRUE(item.isVisible()) << "that is no cost";
            Type(item, "pdmItemCost", QStringLiteral("0,05"));
            item.findChild<QComboBox*>(QStringLiteral("pdmItemSource"))->setCurrentIndex(1);
            item.accept();
        });
        ButtonIn(dialog, "pdmItemsNew")->click();
        ASSERT_TRUE(QTest::qWaitFor([&]() { return table->rowCount() == 2; }, 20000));
        table->selectAll();
        Next<QDialog>([](QDialog& item) {
            Type(item, "pdmItemSupplier", QStringLiteral("Colors Ltd"));
            Shoot(item, "pdm-item");
            item.accept();
        });
        ButtonIn(dialog, "pdmItemsEdit")->click();
        Wait(dialog, "pdmItemsState");
        const QString file = folder.filePath(QStringLiteral("items.csv"));
        PickFile(file);
        ButtonIn(dialog, "pdmItemsExport")->click();
        QFile csv(file);
        ASSERT_TRUE(csv.open(QIODevice::ReadOnly));
        EXPECT_TRUE(csv.readAll().contains("\"P-001\",\"Glue\",\"Bought\",\"Colors Ltd\""));
        Shoot(dialog, "pdm-items");
        Type(dialog, "pdmItemsWords", QStringLiteral("paint red"));
        table->selectRow(0);
        EXPECT_EQ(table->isRowHidden(0), false);
        EXPECT_EQ(table->isRowHidden(1), true);
        Next<QMessageBox>([](QMessageBox& box) { box.button(QMessageBox::Yes)->click(); });
        ButtonIn(dialog, "pdmItemsDelete")->click();
        ASSERT_TRUE(QTest::qWaitFor([&]() { return table->rowCount() == 1; }, 20000));
        dialog.reject();
    });
    Click("pdmItemsButton");
    Settle();
    const auto items = vault->Items({}).items;
    ASSERT_EQ(items.size(), 1U);
    EXPECT_EQ(items[0], (pdm::Item{"P-001", "Glue", pdm::Source::Bought, "", "Colors Ltd", "", "0.05", "EUR", ""}));
}

TEST_F(DesktopPdmItemsTest, TheWorkshopListChangesWithoutTheDesign) {
    Store("shaft.SPARK", "S-1");
    Store("motor.SPARKS", "M-1", {{"shaft.SPARK", 2}});
    const auto top = Store("pump.SPARKS", "A-1", {{"motor.SPARKS", 2}, {"shaft.SPARK", 1}});
    vault->StoreItems(ben, {{.number = "G-1", .description = "Glue", .source = pdm::Source::Bought, .unit = "ml", .cost = "0.5", .currency = "EUR"},
                            {.number = "S-1", .description = "Shaft", .cost = "3", .currency = "EUR"}});
    Connect();
    SelectFile(QStringLiteral("shaft.SPARK"));
    EXPECT_FALSE(Button("pdmManufacturingButton")->isEnabled());
    SelectFile(QStringLiteral("pump.SPARKS"));
    Next<QDialog>([&](QDialog& dialog) {
        ASSERT_EQ(dialog.objectName(), QStringLiteral("pdmManufacturingDialog"));
        auto* levels = dialog.findChild<QTreeWidget*>(QStringLiteral("pdmManufacturingLevels"));
        auto* totals = dialog.findChild<QTreeWidget*>(QStringLiteral("pdmManufacturingTotals"));
        const auto* costs = dialog.findChild<QLabel*>(QStringLiteral("pdmManufacturingCosts"));
        ASSERT_TRUE(QTest::qWaitFor([&]() { return levels->topLevelItemCount() == 1; }, 20000));
        EXPECT_EQ(Line(totals, QStringLiteral("shaft.SPARK"))->text(2), QStringLiteral("5"));
        EXPECT_TRUE(costs->text().contains(QLocale().toString(15.0, 'f', 2) + QStringLiteral(" EUR"))) << costs->text().toStdString();
        Line(levels, QStringLiteral("motor.SPARKS"))->setExpanded(true);
        EXPECT_FALSE(ButtonIn(dialog, "pdmManufacturingAdd")->isEnabled()) << "to which assembly?";

        Choose(levels, QStringLiteral("motor.SPARKS"));
        Next<QDialog>([](QDialog& part) {
            ASSERT_EQ(part.objectName(), QStringLiteral("pdmListPartDialog"));
            auto* which = part.findChild<QComboBox*>(QStringLiteral("pdmListPartNumber"));
            which->setCurrentIndex(which->findData(QStringLiteral("G-1")));
            Type(part, "pdmListPartQuantity", QStringLiteral("2.5"));
            part.accept();
        });
        ButtonIn(dialog, "pdmManufacturingAdd")->click();
        ASSERT_TRUE(QTest::qWaitFor([&]() { return Line(levels, QStringLiteral("Glue")) != nullptr; }, 20000)) << "the motor stays open";
        EXPECT_EQ(Line(totals, QStringLiteral("Glue"))->text(2), QStringLiteral("5"));

        Choose(levels, QStringLiteral("Hex head screw"));
        EXPECT_FALSE(ButtonIn(dialog, "pdmManufacturingReset")->isEnabled());
        ButtonIn(dialog, "pdmManufacturingLeaveOut")->click();
        Wait(dialog, "pdmManufacturingState");
        Choose(levels, QStringLiteral("Hex head screw"));
        EXPECT_TRUE(Line(levels, QStringLiteral("Hex head screw"))->font(0).strikeOut());
        ButtonIn(dialog, "pdmManufacturingReset")->click();
        Wait(dialog, "pdmManufacturingState");
        Choose(levels, QStringLiteral("Hex head screw"));
        Next<QDialog>([](QDialog& part) {
            Type(part, "pdmListPartQuantity", QStringLiteral("5"));
            part.accept();
        });
        ButtonIn(dialog, "pdmManufacturingQuantity")->click();
        Wait(dialog, "pdmManufacturingState");
        Shoot(dialog, "pdm-manufacturing");

        const QString file = folder.filePath(QStringLiteral("list.csv"));
        PickFile(file);
        ButtonIn(dialog, "pdmManufacturingExport")->click();
        QFile csv(file);
        ASSERT_TRUE(csv.open(QIODevice::ReadOnly));
        const QByteArray text = csv.readAll();
        EXPECT_TRUE(text.contains("\"2\",\"Glue\",\"\",\"2.5\",\"ml\",\"Bought\"")) << text.toStdString();

        dialog.findChild<QTabWidget*>(QStringLiteral("pdmManufacturingTabs"))->setCurrentIndex(1);
        Shoot(dialog, "pdm-manufacturing-totals");
        Choose(totals, QStringLiteral("motor.SPARKS"));
        Next<QDialog>([](QDialog& item) {
            item.findChild<QComboBox*>(QStringLiteral("pdmItemSource"))->setCurrentIndex(1);
            item.accept();
        });
        ButtonIn(dialog, "pdmManufacturingEdit")->click();
        ASSERT_TRUE(QTest::qWaitFor([&]() { return Line(totals, QStringLiteral("Glue")) == nullptr; }, 20000)) << "it comes with the bought motor";
        EXPECT_TRUE(costs->text().contains(QStringLiteral("missing"))) << costs->text().toStdString();
        dialog.reject();
    });
    Click("pdmManufacturingButton");
    Settle();
    const auto changes = vault->Items({"A-1", "M-1"}).changes;
    ASSERT_EQ(changes.size(), 2U);
    EXPECT_EQ(changes[0], (pdm::ListChange{"M-1", "G-1", pdm::ListChange::Kind::Add, 2.5}));
    EXPECT_EQ(changes[1].quantity, 5.0);
    EXPECT_EQ(vault->Files({top}).at(0).version, 1);
}

TEST_F(DesktopPdmItemsTest, ComparesVersionsInThePartsList) {
    Store("shaft.SPARK", "S-1");
    Store("cover.SPARK", "C-1");
    const auto top = Store("pump.SPARKS", "A-1", {{"shaft.SPARK", 1}});
    Store("pump.SPARKS", "A-1", {{"shaft.SPARK", 3}, {"cover.SPARK", 1}}, top);
    Connect();
    SelectFile(QStringLiteral("pump.SPARKS"));
    Next<QDialog>([&](QDialog& dialog) {
        dialog.findChild<QTabWidget*>(QStringLiteral("pdmStructureTabs"))->setCurrentIndex(2);
        auto* list = dialog.findChild<QTreeWidget*>(QStringLiteral("pdmCompareList"));
        ASSERT_TRUE(QTest::qWaitFor([&]() { return list->topLevelItemCount() == 2; }, 20000));
        EXPECT_EQ(list->topLevelItem(0)->text(1), QStringLiteral("New"));
        EXPECT_EQ(list->topLevelItem(1)->text(2), QStringLiteral("1"));
        EXPECT_EQ(list->topLevelItem(1)->text(3), QStringLiteral("3"));
        Shoot(dialog, "pdm-compare");
        const QString file = folder.filePath(QStringLiteral("changes.csv"));
        PickFile(file);
        ButtonIn(dialog, "pdmCompareExport")->click();
        EXPECT_TRUE(QFile::exists(file));
        auto* before = dialog.findChild<QComboBox*>(QStringLiteral("pdmCompareBefore"));
        before->setCurrentIndex(0);
        const auto* state = dialog.findChild<QLabel*>(QStringLiteral("pdmCompareState"));
        ASSERT_TRUE(QTest::qWaitFor([&]() { return state->text().contains(QStringLiteral("same parts")); }, 20000));
        dialog.reject();
    });
    Click("pdmPartsListButton");
    Settle();
}

} // namespace
