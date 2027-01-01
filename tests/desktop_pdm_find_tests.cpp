// Find, Same Shape and Edit Properties in the Spark Vault tab.
#include "desktop_pdm_fixture.hpp"
#include "pdm_same_shape.hpp"
#include "spark3d/package/part_numbers.hpp"
#include "spark3d/services/pdm/file_search.hpp"
#include "spark3d/ui/desktop/touch_dialogs.hpp"

#include <QMessageBox>
#include <QSpinBox>

#include <filesystem>

namespace {

class DesktopPdmFindTest : public DesktopPdmTest {
protected:
    void AddBoxFile(const QString& name, double x, double y, double z) {
        Run("file.new");
        AddBox(x, y, z);
        // The space at the end is no change that Edit Properties would save.
        ASSERT_TRUE(session.SetRecord("project", R"({"own":[{"name":"Shelf","value":"A1 "}]})").ok);
        NextNewFile(name, QStringLiteral("First"), false);
        Click("pdmAddDocumentButton");
        Settle();
    }
    static void Shoot(QDialog& dialog, const char* name) {
        if (const QString pictures = qEnvironmentVariable("SPARK3D_TEST_PICTURES"); !pictures.isEmpty()) {
            dialog.grab().save(pictures + QLatin1Char('/') + QString::fromLatin1(name) + QStringLiteral(".png"));
        }
    }
    QStringList Listed() {
        QStringList names;
        for (int i = 0; i < Table()->rowCount(); ++i) {
            names << Table()->item(i, 0)->text();
        }
        names.sort();
        return names;
    }
    QTreeWidgetItem* Line(const QString& text) {
        const auto found = workspace.findChild<QTreeWidget*>(QStringLiteral("pdmFolders"))->findItems(text, Qt::MatchExactly);
        return found.isEmpty() ? nullptr : found.front();
    }
    pdm::FileInfo File(const char* path) { return vault->FilesAt({path}).at(0); }
};

TEST_F(DesktopPdmFindTest, PropertiesOfManyFilesAndSavedSearches) {
    Connect();
    AddBoxFile(QStringLiteral("bolt.SPARK"), 5, 5, 40);
    AddBoxFile(QStringLiteral("nut.SPARK"), 9, 9, 5);
    AddBoxFile(QStringLiteral("plate.SPARK"), 90, 60, 2);
    vault->SetState({"ada", pdm::Role::Administrator}, {File("plate.SPARK").id}, pdm::State::Released, {});
    Click("pdmRefreshButton");
    Settle();
    Table()->selectAll();
    Settle();
    Next<QDialog>([](QDialog& dialog) {
        ASSERT_EQ(dialog.objectName(), QStringLiteral("pdmPropertyDialog"));
        auto* files = dialog.findChild<QTableWidget*>(QStringLiteral("pdmPropertyFiles"));
        ASSERT_TRUE(QTest::qWaitFor([&]() { return files->rowCount() == 3 && files->isEnabled(); }, 20000));
        auto* save = dialog.findChild<QPushButton*>(QStringLiteral("pdmPropertySave"));
        EXPECT_FALSE(save->isEnabled());
        dialog.findChild<QComboBox*>(QStringLiteral("pdmPropertyName"))->setEditText(QStringLiteral("Vendor"));
        Type(dialog, "pdmPropertyValue", QStringLiteral("Acme"));
        dialog.findChild<QPushButton*>(QStringLiteral("pdmPropertyFill"))->click();
        dialog.findChild<QComboBox*>(QStringLiteral("pdmPropertyName"))->setEditText(QStringLiteral("Coating"));
        Type(dialog, "pdmPropertyValue", QStringLiteral("Zinc"));
        dialog.findChild<QPushButton*>(QStringLiteral("pdmPropertyFill"))->click();
        const int row = files->findItems(QStringLiteral("bolt.SPARK"), Qt::MatchExactly).front()->row();
        int cost = 0;
        for (int column = 0; column < files->columnCount(); ++column) {
            cost = files->horizontalHeaderItem(column)->text() == QStringLiteral("Cost") ? column : cost;
        }
        files->item(row, cost)->setText(QStringLiteral("0.15"));
        EXPECT_EQ(files->findItems(QStringLiteral("Acme"), Qt::MatchExactly).size(), 2) << "the released file stays as it is";
        Type(dialog, "pdmPropertyComment", QStringLiteral("Bought now"));
        Shoot(dialog, "pdm-edit-properties");
        { // The keyboard of a tablet leaves this much of a screen of 800.
            const QRect before = dialog.geometry();
            dialog.setGeometry(spark3d::ui::desktop::AboveKeyboard(before, 0, 420));
            QCoreApplication::processEvents();
            EXPECT_LE(dialog.height(), 420);
            EXPECT_LE(save->mapTo(&dialog, QPoint(0, save->height())).y(), dialog.height());
            EXPECT_GE(files->viewport()->height(), 60) << "room for the cell that the user types in";
            Shoot(dialog, "pdm-edit-properties-low");
            dialog.setGeometry(before);
        }
        ASSERT_TRUE(save->isEnabled());
        save->click();
        EXPECT_FALSE(dialog.isVisible()) << dialog.findChild<QLabel*>(QStringLiteral("pdmPropertyState"))->text().toStdString();
    });
    Click("pdmEditPropertiesButton");
    Settle();
    EXPECT_EQ(File("bolt.SPARK").version, 2);
    EXPECT_EQ(File("bolt.SPARK").comment, "Bought now");
    EXPECT_EQ(File("bolt.SPARK").properties.at("Cost"), "0.15");
    EXPECT_EQ(File("nut.SPARK").properties.at("Coating"), "Zinc");
    EXPECT_EQ(File("plate.SPARK").version, 1);

    Next<QDialog>([](QDialog& dialog) {
        ASSERT_EQ(dialog.objectName(), QStringLiteral("pdmSearchDialog"));
        const auto* count = dialog.findChild<QLabel*>(QStringLiteral("pdmSearchCount"));
        EXPECT_EQ(count->text(), QStringLiteral("3 of 3 files"));
        dialog.findChild<QComboBox*>(QStringLiteral("pdmSearchProperty0"))->setEditText(QStringLiteral("Vendor"));
        Type(dialog, "pdmSearchValue0", QStringLiteral("acme"));
        EXPECT_EQ(count->text(), QStringLiteral("2 of 3 files"));
        dialog.findChild<QComboBox*>(QStringLiteral("pdmSearchProperty1"))->setEditText(QStringLiteral("Cost"));
        dialog.findChild<QComboBox*>(QStringLiteral("pdmSearchCompare1"))->setCurrentIndex(static_cast<int>(pdm::Compare::AtMost));
        Type(dialog, "pdmSearchValue1", QStringLiteral("1"));
        dialog.findChild<QCheckBox*>(QStringLiteral("pdmSearchState0"))->setChecked(true);
        EXPECT_EQ(count->text(), QStringLiteral("1 of 3 files"));
        Type(dialog, "pdmSearchName", QStringLiteral("Cheap parts"));
        dialog.findChild<QPushButton*>(QStringLiteral("pdmSaveSearch"))->click();
        Shoot(dialog, "pdm-find");
        dialog.accept();
    });
    Click("pdmFindButton");
    Settle();
    EXPECT_EQ(Listed(), QStringList{QStringLiteral("bolt.SPARK")});
    auto* tree = workspace.findChild<QTreeWidget*>(QStringLiteral("pdmFolders"));
    ASSERT_NE(Line(QStringLiteral("Cheap parts")), nullptr);
    EXPECT_EQ(tree->currentItem(), Line(QStringLiteral("Cheap parts")));

    tree->setCurrentItem(tree->topLevelItem(0));
    Settle();
    EXPECT_EQ(Listed().size(), 3);
    tree->setCurrentItem(Line(QStringLiteral("Cheap parts")));
    Settle();
    EXPECT_EQ(Listed(), QStringList{QStringLiteral("bolt.SPARK")});

    // Without it, what was found last has a line of its own.
    Next<QDialog>([](QDialog& dialog) {
        dialog.findChild<QPushButton*>(QStringLiteral("pdmDeleteSearch"))->click();
        dialog.findChild<QComboBox*>(QStringLiteral("pdmSearchProperty1"))->setEditText({});
        dialog.accept();
    });
    Click("pdmFindButton");
    Settle();
    EXPECT_EQ(Listed().size(), 2);
    EXPECT_EQ(Line(QStringLiteral("Cheap parts")), nullptr);
    EXPECT_EQ(tree->currentItem(), Line(QStringLiteral("Found Files")));
}

TEST_F(DesktopPdmFindTest, OneClickStartsTypingAndClosingAsks) {
    Connect();
    AddBoxFile(QStringLiteral("bolt.SPARK"), 5, 5, 40);
    AddBoxFile(QStringLiteral("nut.SPARK"), 9, 9, 5);
    Table()->selectAll();
    Settle();
    Next<QDialog>([this](QDialog& dialog) {
        auto* files = dialog.findChild<QTableWidget*>(QStringLiteral("pdmPropertyFiles"));
        ASSERT_TRUE(QTest::qWaitFor([&]() { return files->rowCount() == 2 && files->isEnabled(); }, 20000));
        dialog.activateWindow();
        ASSERT_TRUE(QTest::qWaitForWindowActive(&dialog));
        const auto click = [&](int row, int column, Qt::KeyboardModifiers keys = Qt::NoModifier) {
            const auto at = files->visualItemRect(files->item(row, column)).center();
            QTest::mouseClick(files->viewport(), Qt::LeftButton, keys, at);
        };
        const auto cell = [&]() { return files->viewport()->findChild<QLineEdit*>(); };
        auto* save = dialog.findChild<QPushButton*>(QStringLiteral("pdmPropertySave"));
        click(0, 0);
        EXPECT_EQ(cell(), nullptr) << "names of files are no properties";
        click(0, 1);
        ASSERT_NE(cell(), nullptr);
        EXPECT_TRUE(save->isEnabled()) << "the open cell counts";
        QTest::keyClicks(cell(), QStringLiteral("P-7"));
        click(1, 1, Qt::ControlModifier); // Chooses both for Fill In
        EXPECT_EQ(files->selectedItems().size(), 2);
        EXPECT_EQ(files->item(0, 1)->text(), QStringLiteral("P-7"));

        for (const auto button : {QMessageBox::Cancel, QMessageBox::Discard}) {
            Next<QMessageBox>([button](QMessageBox& box) { box.button(button)->click(); });
            dialog.close();
            EXPECT_EQ(dialog.isVisible(), button == QMessageBox::Cancel);
        }
    });
    Click("pdmEditPropertiesButton");
    Settle();
    EXPECT_EQ(File("bolt.SPARK").version, 1);

    // Nothing typed, so nothing to ask
    Next<QDialog>([](QDialog& dialog) {
        dialog.close();
        EXPECT_FALSE(dialog.isVisible());
    });
    Click("pdmEditPropertiesButton");
    Settle();
}

TEST_F(DesktopPdmFindTest, SameShape) {
    Connect();
    AddBoxFile(QStringLiteral("block.SPARK"), 10, 20, 30);
    AddBoxFile(QStringLiteral("turned.SPARK"), 30, 10, 20);
    AddBoxFile(QStringLiteral("large.SPARK"), 20, 40, 60);
    AddBoxFile(QStringLiteral("rod.SPARK"), 5, 5, 200);
    const auto wait = [](QDialog& dialog, int count) {
        auto* files = dialog.findChild<QTableWidget*>(QStringLiteral("pdmSameShapeFiles"));
        ASSERT_TRUE(QTest::qWaitFor([&]() { return files->rowCount() == count; }, 60000))
            << files->rowCount() << dialog.findChild<QLabel*>(QStringLiteral("pdmSameShapeState"))->text().toStdString();
    };
    SelectFile(QStringLiteral("block.SPARK"));
    Next<QDialog>([&](QDialog& dialog) {
        ASSERT_EQ(dialog.objectName(), QStringLiteral("pdmSameShapeDialog"));
        wait(dialog, 2);
        dialog.findChild<QSpinBox*>(QStringLiteral("pdmSameShapeLeast"))->setValue(30);
        EXPECT_GE(dialog.findChild<QTableWidget*>(QStringLiteral("pdmSameShapeFiles"))->rowCount(), 2);
        dialog.findChild<QSpinBox*>(QStringLiteral("pdmSameShapeLeast"))->setValue(95);
        Shoot(dialog, "pdm-same-shape");
        dialog.findChild<QPushButton*>(QStringLiteral("pdmSameShapeShow"))->click();
    });
    Click("pdmSameShapeButton");
    Settle();
    EXPECT_EQ(Listed(), QStringList({QStringLiteral("large.SPARK"), QStringLiteral("turned.SPARK")}));

    Table()->clearSelection();
    Settle();
    Next<QDialog>([&](QDialog& dialog) {
        wait(dialog, 2);
        dialog.findChild<QPushButton*>(QStringLiteral("pdmSameShapeShow"))->click();
    });
    Click("pdmSameShapeButton");
    Settle();
    EXPECT_EQ(Listed(), QStringList({QStringLiteral("block.SPARK"), QStringLiteral("turned.SPARK")})) << "the larger one is another part";
}

TEST_F(DesktopPdmFindTest, SavingDoesNotUndoWhatAnotherProgramChanged) {
    Connect();
    AddPart(QStringLiteral("arm"), true);
    const auto file = std::filesystem::path(Copy("arm.SPARK").toStdU16String());
    const auto partNumber = [&file]() { return spark3d::package::PartNumbersIn(file)[""]; };
    ASSERT_EQ(spark3d::package::SetPartNumbers(file, {{"", "P-9"}}), ""); // As Spark Vault does as a program of its own
    ASSERT_EQ(partNumber(), "P-9");

    Edit();
    Next<QMessageBox>([](QMessageBox& box) {
        ASSERT_EQ(box.objectName(), QStringLiteral("diskChangesGuard"));
        box.button(QMessageBox::Cancel)->click();
    });
    Run("file.save");
    EXPECT_EQ(partNumber(), "P-9");
    EXPECT_TRUE(title.ends_with("*")) << title << " the work is still there";

    Next<QMessageBox>([](QMessageBox& box) {
        ASSERT_EQ(box.objectName(), QStringLiteral("diskChangesGuard"));
        for (auto* button : box.buttons()) {
            if (box.buttonRole(button) == QMessageBox::DestructiveRole) {
                button->click();
                return;
            }
        }
    });
    Run("file.save");
    EXPECT_EQ(partNumber(), "") << "as the user chose";
    Edit();
    Run("file.save"); // Its own changes are no reason to ask.
    EXPECT_FALSE(title.ends_with("*")) << title << Error();
}

} // namespace
