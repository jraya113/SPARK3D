#include "desktop_test_fixture.hpp"
#include "material_catalog.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/viewport/pbr_materials.hpp"

#include <QLineEdit>
#include <QListWidget>
#include <QTableWidget>

#include <set>

namespace {

namespace desktop = spark3d::ui::desktop;
namespace materials = spark3d::materials;

class DesktopMaterialTest : public DesktopWorkspaceTest {
protected:
    ~DesktopMaterialTest() override {
        desktop::SaveOwnMaterials({});
        desktop::SaveFavoriteMaterials(favorites);
    }

    /// Opens the Materials window and hands it to `use`, which closes it.
    void Use(const std::function<void(QDialog&)>& use) {
        ClickAndUse(QStringLiteral("materialsButton"), [&](QDialog& window) {
            ASSERT_EQ(window.objectName(), QStringLiteral("materialsWindow"));
            use(window);
            window.close();
        });
    }

    static QTableWidget& Table(QDialog& window) { return *window.findChild<QTableWidget*>(QStringLiteral("materialTable")); }
    static void Search(QDialog& window, const char* text) {
        window.findChild<QLineEdit*>(QStringLiteral("materialSearch"))->setText(QString::fromLatin1(text));
    }
    static QPushButton& Button(QDialog& window, const char* name) { return *window.findChild<QPushButton*>(QString::fromLatin1(name)); }
    static std::string Name(QDialog& window) { return window.findChild<QLabel*>(QStringLiteral("materialName"))->text().toStdString(); }

    /// Presses a button that opens the form for the values, fills it in and saves.
    static void Fill(QDialog& window, const char* button, const std::map<QString, QString>& values) {
        QTimer::singleShot(0, [&]() {
            auto* form = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            ASSERT_NE(form, nullptr);
            ASSERT_EQ(form->objectName(), QStringLiteral("materialForm"));
            for (const auto& [name, value] : values) {
                auto* field = form->findChild<QLineEdit*>(name);
                ASSERT_NE(field, nullptr) << name.toStdString();
                field->selectAll();
                QTest::keyClicks(field, value);
            }
            for (auto* box : form->findChildren<QPushButton*>()) {
                if (box->text().contains(QStringLiteral("Save"))) {
                    box->click();
                }
            }
            if (form->isVisible()) {
                ADD_FAILURE() << form->findChild<QLabel*>(QStringLiteral("materialProblem"))->text().toStdString();
                form->reject();
            }
        });
        Button(window, button).click();
    }

    QComboBox* choice = workspace.findChild<QComboBox*>(QStringLiteral("materialChoice"));
    QComboBox* finish = workspace.findChild<QComboBox*>(QStringLiteral("appearanceChoice"));
    QStringList favorites = desktop::FavoriteMaterials();
};

TEST_F(DesktopMaterialTest, EveryMaterialHasAFinishThatExists) {
    for (const auto& m : materials::Library()) {
        EXPECT_TRUE(m.appearance == "default" || spark3d::viewport::FindMaterialPreset(m.appearance)) << m.name << ": " << m.appearance;
    }
    std::set<std::string> ids;
    for (const auto& preset : spark3d::viewport::GetMaterialPresets()) {
        EXPECT_TRUE(ids.insert(preset.id).second) << preset.id;
        EXPECT_FALSE(preset.group.empty()) << preset.id;
    }
    for (const auto& name : favorites) {
        EXPECT_TRUE(desktop::FindMaterial(name)) << name.toStdString();
    }
}

TEST_F(DesktopMaterialTest, WindowListsSearchesAndAssigns) {
    AddBox(100, 100, 100);
    Use([&](QDialog& window) {
        EXPECT_EQ(Table(window).rowCount(), static_cast<int>(materials::Library().size()));
        EXPECT_EQ(Name(window), "Generic") << "it starts at the material of the document";
        Search(window, "7075 t6");
        ASSERT_GE(Table(window).rowCount(), 1);
        EXPECT_EQ(Name(window), "Aluminum 7075-T6");
        const auto* values = window.findChild<QTableWidget*>(QStringLiteral("materialValues"));
        std::map<QString, QString> shown;
        for (int row = 0; row < values->rowCount(); ++row) {
            shown[values->item(row, 0)->text()] = values->item(row, 1)->text();
        }
        EXPECT_EQ(shown["Mass of this model"], QStringLiteral("2.81 kg"));
        EXPECT_EQ(shown.count("Yield strength"), 1u);
        EXPECT_TRUE(window.findChild<QLabel*>(QStringLiteral("materialAbout"))->text().contains(QStringLiteral("FreeCAD")));
        EXPECT_FALSE(Button(window, "editMaterial").isEnabled());
        Button(window, "assignMaterial").click();
    });
    EXPECT_EQ(choice->currentText(), QStringLiteral("Aluminum 7075-T6"));
    EXPECT_EQ(finish->currentData().toString(), QStringLiteral("aluminum_brushed"));
    EXPECT_TRUE(workspace.IsModified());
}

TEST_F(DesktopMaterialTest, NothingFoundLeavesNothingToChoose) {
    Use([&](QDialog& window) {
        Search(window, "no such thing");
        EXPECT_EQ(Table(window).rowCount(), 0);
        EXPECT_FALSE(Button(window, "assignMaterial").isEnabled());
        EXPECT_FALSE(Button(window, "copyMaterial").isEnabled());
    });
    EXPECT_EQ(choice->currentText(), QStringLiteral("Generic"));
}

TEST_F(DesktopMaterialTest, ColumnsSortByNumber) {
    Use([&](QDialog& window) {
        auto& table = Table(window);
        table.sortByColumn(2, Qt::DescendingOrder);
        EXPECT_EQ(table.item(0, 0)->text(), QStringLiteral("Iridium, Pure"));
        window.findChild<QListWidget*>(QStringLiteral("materialCategories"))->setCurrentRow(1); // Favorites
        EXPECT_EQ(table.rowCount(), static_cast<int>(favorites.size()));
        EXPECT_EQ(table.item(0, 0)->text(), QStringLiteral("Stainless Steel 304"));
    });
}

TEST_F(DesktopMaterialTest, LastEntryOfTheListOpensTheWindow) {
    bool opened = false;
    QTimer::singleShot(50, [&]() {
        if (auto* window = qobject_cast<QDialog*>(QApplication::activeModalWidget())) {
            opened = window->objectName() == QLatin1String("materialsWindow");
            window->close();
        }
    });
    choice->setCurrentIndex(choice->count() - 1);
    EXPECT_EQ(choice->currentText(), QStringLiteral("Generic"));
    QTest::qWait(150);
    EXPECT_TRUE(opened);
    EXPECT_EQ(choice->currentText(), QStringLiteral("Generic"));
}

TEST_F(DesktopMaterialTest, FavoritesAreInTheList) {
    Use([&](QDialog& window) {
        Search(window, "ochroma");
        ASSERT_EQ(Table(window).rowCount(), 1);
        Button(window, "favoriteMaterial").click();
        EXPECT_EQ(Button(window, "favoriteMaterial").text(), QStringLiteral("Remove from Favorites"));
    });
    ASSERT_GE(choice->findText(QStringLiteral("Balsa")), 0);
    choice->setCurrentText(QStringLiteral("Balsa"));
    EXPECT_EQ(finish->currentData().toString(), QStringLiteral("wood_pine"));
    EXPECT_NE(status.find("Balsa"), std::string::npos);
}

TEST_F(DesktopMaterialTest, OwnMaterialStaysWithTheDocument) {
    AddBox(10, 10, 10);
    Use([&](QDialog& window) {
        Fill(window, "newMaterial", {{"name", "Shop Resin"}, {"density", "1234.5"}, {"youngs", "2.5"}});
        EXPECT_EQ(Name(window), "Shop Resin");
        EXPECT_TRUE(Button(window, "editMaterial").isEnabled());
        Button(window, "assignMaterial").click();
    });
    EXPECT_EQ(choice->currentText(), QStringLiteral("Shop Resin"));
    ASSERT_TRUE(desktop::FindMaterial("Shop Resin"));
    EXPECT_NEAR(desktop::FindMaterial("Shop Resin")->youngsModulus.value_or(0), 2500.0, 1.0e-9);

    const QString path = folder.filePath(QStringLiteral("own.SPARK"));
    PickFile(path);
    Run("file.save");
    ASSERT_TRUE(QFileInfo::exists(path)) << status;

    desktop::SaveOwnMaterials({}); // As on another computer
    Run("file.close");
    EXPECT_EQ(choice->currentText(), QStringLiteral("Generic"));
    EXPECT_LT(choice->findText(QStringLiteral("Shop Resin")), 0);
    PickFile(path);
    Run("file.open");
    EXPECT_EQ(choice->currentText(), QStringLiteral("Shop Resin")) << status;
    EXPECT_FALSE(workspace.IsModified());
    choice->setCurrentText(QStringLiteral("ABS"));
    EXPECT_TRUE(workspace.IsModified());
    choice->setCurrentText(QStringLiteral("Shop Resin"));
    EXPECT_FALSE(workspace.IsModified());
    Use([&](QDialog& window) {
        EXPECT_EQ(Name(window), "Shop Resin");
        EXPECT_FALSE(Button(window, "editMaterial").isEnabled());
    });
}

TEST_F(DesktopMaterialTest, DocumentKeepsTheValuesOfALibraryMaterial) {
    AddBox(100, 100, 100);
    choice->setCurrentText(QStringLiteral("ABS"));
    const auto abs = *materials::Find("ABS");
    const QString path = folder.filePath(QStringLiteral("kept.SPARK"));
    PickFile(path);
    Run("file.save");
    auto state = spark3d::document::LoadDocument(path.toStdString());
    ASSERT_TRUE(state) << state.error;
    EXPECT_EQ(materials::ReadCsv(state.value.properties["materialData"], "ABS"), abs);
    Use([&](QDialog& window) { EXPECT_EQ(Table(window).rowCount(), static_cast<int>(materials::Library().size())); });

    // As from a version of SPARK3D whose library had another density.
    auto older = abs;
    older.density = 2000.0;
    state.value.properties["materialData"] = materials::WriteCsv({&older, 1});
    ASSERT_TRUE(spark3d::document::SaveDocument(state.value, path.toStdString()));
    ASSERT_TRUE(workspace.OpenFile(path)) << status;
    EXPECT_EQ(choice->currentText(), QStringLiteral("ABS"));
    EXPECT_FALSE(workspace.IsModified());
    Use([&](QDialog& window) {
        EXPECT_EQ(Table(window).rowCount(), static_cast<int>(materials::Library().size()) + 1);
        const auto* values = window.findChild<QTableWidget*>(QStringLiteral("materialValues"));
        EXPECT_EQ(values->item(0, 1)->text(), QStringLiteral("2000 kg/m³"));
        EXPECT_FALSE(Button(window, "editMaterial").isEnabled());
        // The other one with this name has the values of the library.
        for (int row = 0; row < Table(window).rowCount(); ++row) {
            if (Table(window).item(row, 0)->text() == QStringLiteral("ABS")) {
                Table(window).selectRow(row);
            }
        }
        Button(window, "assignMaterial").click();
    });
    EXPECT_TRUE(workspace.IsModified());
    Run("file.save");
    state = spark3d::document::LoadDocument(path.toStdString());
    EXPECT_EQ(materials::ReadCsv(state.value.properties["materialData"], "ABS"), abs);
}

TEST_F(DesktopMaterialTest, CopyCanBeChangedAndTheDocumentFollows) {
    Use([&](QDialog& window) {
        Search(window, "6061-T6");
        Fill(window, "copyMaterial", {{"name", "Our Aluminum"}});
        Button(window, "assignMaterial").click();
    });
    const auto original = *materials::Find("Aluminum 6061-T6");
    EXPECT_EQ(desktop::FindMaterial("Our Aluminum")->resistivity, original.resistivity) << "untouched values keep their digits";
    Use([&](QDialog& window) {
        EXPECT_EQ(Name(window), "Our Aluminum");
        Fill(window, "editMaterial", {{"name", "Our Alloy"}, {"density", "2650"}});
    });
    EXPECT_EQ(choice->currentText(), QStringLiteral("Our Alloy"));
    EXPECT_FALSE(desktop::FindMaterial("Our Aluminum"));
    EXPECT_DOUBLE_EQ(desktop::FindMaterial("Our Alloy")->density, 2650.0);
    EXPECT_EQ(*materials::Find("Aluminum 6061-T6"), original);
}

TEST_F(DesktopMaterialTest, FormRefusesWrongValuesAndTakenNames) {
    const auto refused = [&](QDialog& window, const std::map<QString, QString>& values, const char* reason) {
        QTimer::singleShot(0, [&]() {
            auto* form = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            for (const auto& [name, value] : values) {
                QTest::keyClicks(form->findChild<QLineEdit*>(name), value);
            }
            for (auto* button : form->findChildren<QPushButton*>()) {
                if (button->text().contains(QStringLiteral("Save"))) {
                    button->click();
                }
            }
            const auto said = form->findChild<QLabel*>(QStringLiteral("materialProblem"))->text().toStdString();
            EXPECT_NE(said.find(reason), std::string::npos) << said;
            form->reject();
        });
        Button(window, "newMaterial").click();
    };
    Use([&](QDialog& window) {
        refused(window, {{"density", "5"}}, "name");
        refused(window, {{"name", "Q"}}, "density");
        refused(window, {{"name", "Q"}, {"density", "5"}, {"yield", "strong"}}, "not a number");
        refused(window, {{"name", "abs"}, {"density", "5"}}, "already");
    });
    EXPECT_TRUE(desktop::OwnMaterials().empty());
}

TEST_F(DesktopMaterialTest, OlderDocumentsOpenWithTheirMaterial) {
    const auto open = [&](const char* material) {
        auto state = session.ExportState();
        state.properties = {{"material", material}, {"appearance", "default"}};
        const QString path = folder.filePath(QStringLiteral("old.SPARK"));
        ASSERT_TRUE(spark3d::document::SaveDocument(state, path.toStdString()));
        Run("file.close");
        PickFile(path);
        Run("file.open");
    };
    open("Aluminum 6061");
    EXPECT_EQ(choice->currentText(), QStringLiteral("Aluminum 6061-T6")) << status;
    EXPECT_EQ(finish->currentData().toString(), QStringLiteral("default"));
    EXPECT_FALSE(workspace.IsModified());
    open("Unobtainium");
    EXPECT_EQ(choice->currentText(), QStringLiteral("Generic"));
    EXPECT_NE(Error().find("Unobtainium"), std::string::npos) << Error();
}

} // namespace

TEST_F(DesktopMaterialTest, OneBodyHasAMaterialOfItsOwn) {
    AddBox(100, 100, 100);
    const auto heavy = AddBox(100, 100, 100, {200, 0, 0});
    Select(Face(heavy, {0, 0, 1})); // A face stands for its body.
    ClickAndUse(QStringLiteral("bodyMaterialButton"), [&](QDialog& panel) {
        auto* material = panel.findChild<QComboBox*>(QStringLiteral("material"));
        EXPECT_TRUE(material->lineEdit()->inputMethodHints().testFlag(Qt::ImhNoPredictiveText));
        material->setEditText(QStringLiteral("no such thing"));
        panel.accept();
        EXPECT_NE(panel.result(), QDialog::Accepted);
        material->setEditText(QStringLiteral("aluminum 7075-t6")); // Case does not matter.
        panel.accept();
        if (panel.result() != QDialog::Accepted) {
            ADD_FAILURE() << panel.findChild<QLabel*>(QStringLiteral("panelMessage"))->text().toStdString();
            panel.reject();
        }
    });
    EXPECT_TRUE(workspace.IsModified());
    const auto name = workspace.MaterialOfBody(heavy).name;
    EXPECT_EQ(name, "Aluminum 7075-T6");
    EXPECT_NE(Row(NameOf(heavy) + ": " + name), nullptr);
    EXPECT_EQ(choice->currentText(), QStringLiteral("Generic")) << "the document keeps its material";

    ClickAndUse(QStringLiteral("massPropertiesButton"), [&](QDialog& panel) {
        const QString text = panel.findChild<QLabel*>(QStringLiteral("massProperties"))->text();
        EXPECT_TRUE(text.contains(QString::fromStdString(name))) << text.toStdString();
        EXPECT_FALSE(text.contains(QStringLiteral("Generic"))) << "only the selected body counts";
        panel.reject();
    });
    Run("edit.undo");
    EXPECT_EQ(workspace.MaterialOfBody(heavy).name, "Generic");
}

TEST_F(DesktopMaterialTest, OwnMaterialsOfBodiesTravelWithTheFile) {
    const auto body = AddBox(100, 100, 100);
    materials::Material own = *materials::Find("Generic");
    own.name = "Test Alloy";
    own.density = 5000.0;
    desktop::SaveOwnMaterials({own});
    Select(body);
    ClickAndUse(QStringLiteral("bodyMaterialButton"), [&](QDialog& panel) {
        panel.findChild<QComboBox*>(QStringLiteral("material"))->setEditText(QStringLiteral("Test Alloy"));
        panel.accept();
    });
    desktop::SaveOwnMaterials({}); // As on another computer
    const auto path = folder.filePath(QStringLiteral("alloy.SPARK"));
    PickFile(path);
    Run("file.save");
    ASSERT_TRUE(QFile::exists(path)) << status;
    ASSERT_TRUE(workspace.OpenFile(path)) << status;
    EXPECT_FALSE(workspace.IsModified());
    EXPECT_NEAR(workspace.MaterialOfBody(body).density, 5000.0, 1e-9);
    ClickAndUse(QStringLiteral("massPropertiesButton"), [&](QDialog& panel) {
        const QString text = panel.findChild<QLabel*>(QStringLiteral("massProperties"))->text();
        EXPECT_TRUE(text.startsWith(QStringLiteral("Mass: 5 kg"))) << text.toStdString();
        panel.reject();
    });
}
