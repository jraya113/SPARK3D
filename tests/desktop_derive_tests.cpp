// Versions of placed parts, Derive, and the material and appearance of a version.
#include "desktop_test_fixture.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/configuration_table.hpp"
#include "spark3d/document/document_file.hpp"

#include <QListWidget>
#include <QMenu>
#include <QTableWidget>

namespace {

class DesktopDeriveTest : public DesktopWorkspaceTest {
protected:
    /// A plate with the parameter Length, a sketch, and the versions Short (30) and Long (60, of brass).
    QString SavePlate() {
        DocumentSession part;
        EXPECT_TRUE(part.SetGlobalParameter("Length", "30").ok);
        FeatureNode f;
        f.type = FeatureType::Box;
        f.name = "Plate1";
        f.parameters = {{"dx", 30}, {"dy", 20}, {"dz", 5}};
        f.formulas = {{"dx", "Length"}};
        EXPECT_TRUE(part.AddFeature(f).ok);
        FeatureNode sketch;
        sketch.type = FeatureType::Sketch;
        sketch.name = "Outline1";
        sketch.parameters = {{"plane", 2}};
        spark3d::document::SketchData data;
        data.points = {{1, {0, 0}, false}, {2, {10, 0}, false}};
        data.curves = {{3, spark3d::kernel::SketchCurveKind::Line, {1, 2}, 0.0, false, false, {}, {}}};
        data.nextId = 4;
        sketch.sketch = std::make_shared<const spark3d::document::SketchData>(data);
        const auto added = part.AddFeature(sketch);
        EXPECT_TRUE(added.ok) << added.error;
        spark3d::document::ConfigurationTable table;
        table.parameters = {"Length"};
        table.properties = {"material"};
        table.rows = {{"Short", {{"Length", "30"}}, {}, {{"material", "ABS"}}}, {"Long", {{"Length", "60"}}, {}, {{"material", "PLA"}}}};
        table.active = "Short";
        EXPECT_TRUE(part.SetConfigurations(table).ok);
        const QString path = folder.filePath(QStringLiteral("plate.spark3d"));
        EXPECT_TRUE(spark3d::document::SaveDocument(part.ExportState(), path.toStdString()).ok);
        return path;
    }

    void WhenPanelOpens(const std::function<void(QDialog&)>& use, int tries = 200) {
        QTimer::singleShot(10, [this, use, tries]() {
            auto* panel = OpenDialog();
            if (panel && panel->objectName() == QStringLiteral("commandPanel")) {
                use(*panel);
            } else if (tries > 0) {
                WhenPanelOpens(use, tries - 1);
            } else {
                ADD_FAILURE() << "no panel: " << status;
            }
        });
    }

    /// Clicks a button that asks for a file, and hands the panel that follows to `use`.
    void WithFile(const char* button, const QString& file, const std::function<void(QDialog&)>& use) {
        QTimer::singleShot(0, [this, file, use]() {
            auto* dialog = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
            ASSERT_NE(dialog, nullptr) << status;
            dialog->selectFile(file);
            WhenPanelOpens(use);
            static_cast<QDialog*>(dialog)->accept();
        });
        Click(QString::fromLatin1(button));
    }

    void Edit(const std::string& feature, const std::function<void(QDialog&)>& use) {
        WhenPanelOpens(use);
        auto* browser = workspace.findChild<QTreeWidget*>(QStringLiteral("modelBrowser"));
        auto* row = Row(feature);
        ASSERT_NE(row, nullptr) << feature;
        emit browser->itemDoubleClicked(row, 0);
    }

    static void Tick(QDialog& panel, const char* list, bool on) {
        auto* items = panel.findChild<QListWidget*>(QString::fromLatin1(list));
        ASSERT_NE(items, nullptr) << list;
        ASSERT_GT(items->count(), 0) << list;
        for (int i = 0; i < items->count(); ++i) {
            items->item(i)->setCheckState(on ? Qt::Checked : Qt::Unchecked);
        }
    }

    std::string Material() { return workspace.findChild<QComboBox*>(QStringLiteral("materialChoice"))->currentText().toStdString(); }
};

} // namespace

TEST_F(DesktopDeriveTest, AVersionIsChosenWhenPlacingAndLater) {
    const QString plate = SavePlate();
    WithFile("placeButton", plate, [this](QDialog& panel) {
        EXPECT_EQ(panel.findChild<QComboBox*>(QStringLiteral("version"))->currentText(), QStringLiteral("Short"));
        Accept(panel, {{"version", 1}});
    });
    ExpectAdded(FeatureType::Component, 1);
    EXPECT_EQ(session.ListFeatures()[0].componentConfiguration, "Long");
    EXPECT_NEAR(Volume(LastBody()), 60.0 * 20 * 5, 1e-6);
    EXPECT_TRUE(Row("plate:1")->toolTip(0).contains(QStringLiteral("version Long")));
    EXPECT_EQ(workspace.MaterialOfBody(LastBody()).name, "PLA");

    Edit("plate:1", [this](QDialog& panel) { Accept(panel, {{"version", 0}}); });
    EXPECT_EQ(session.ListFeatures()[0].componentConfiguration, "Short") << Error();
    EXPECT_NEAR(Volume(LastBody()), 30.0 * 20 * 5, 1e-6);
    EXPECT_EQ(workspace.MaterialOfBody(LastBody()).name, "ABS");
}

TEST_F(DesktopDeriveTest, BodiesSketchesAndParametersAreTakenOver) {
    const QString plate = SavePlate();
    ASSERT_TRUE(session.SetGlobalParameter("Length", "5").ok);
    WithFile("deriveButton", plate, [this](QDialog& panel) {
        Tick(panel, "bodies", false);
        panel.accept();
        EXPECT_EQ(panel.findChild<QLabel*>(QStringLiteral("panelMessage"))->text(), QStringLiteral("Choose what to take over."));
        Tick(panel, "bodies", true);
        Tick(panel, "sketches", true);
        Tick(panel, "parameters", true);
        Accept(panel, {{"version", 1}});
    });
    const auto features = session.ListFeatures();
    ASSERT_EQ(features.size(), 3u) << Error();
    EXPECT_EQ(features[0].type, FeatureType::DerivedParameters);
    EXPECT_EQ(features[1].type, FeatureType::Sketch);
    EXPECT_EQ(features[2].type, FeatureType::Derive);
    EXPECT_NEAR(Volume(LastBody()), 60.0 * 20 * 5, 1e-6);
    EXPECT_EQ(session.EvaluateFormula("Length_plate").value, 60.0) << "the name was taken";
    EXPECT_NE(status.find("Length_plate"), std::string::npos) << status;

    Click(QStringLiteral("updateComponentsButton"));
    EXPECT_EQ(status, "All parts are up to date.");

    // The version can be changed later. A derived sketch opens the same panel, not the sketch.
    Edit(features[2].name, [this](QDialog& panel) { Accept(panel, {{"version", 0}}); });
    EXPECT_NEAR(Volume(LastBody()), 30.0 * 20 * 5, 1e-6) << Error();
    Edit(features[1].name, [](QDialog& panel) {
        EXPECT_NE(panel.findChild<QLabel*>(QStringLiteral("source")), nullptr);
        panel.reject();
    });

    // In the table of parameters it is locked.
    QTimer::singleShot(0, [&]() {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        ASSERT_NE(dialog, nullptr);
        auto* table = dialog->findChild<QTableWidget*>(QStringLiteral("parameterTable"));
        for (int row = 0; row < table->rowCount(); ++row) {
            const bool isOwn = table->item(row, 0)->text() == QStringLiteral("Length");
            EXPECT_EQ(table->item(row, 1)->flags().testFlag(Qt::ItemIsEditable), isOwn);
        }
        dialog->accept();
    });
    Click(QStringLiteral("parametersButton"));
    ASSERT_TRUE(session.Undo().ok);
    ASSERT_TRUE(session.Undo().ok); // All of it came in one step.
    EXPECT_TRUE(session.ListFeatures().empty());
}

TEST_F(DesktopDeriveTest, TheFileOfADerivedBodyIsOpened) {
    WithFile("deriveButton", SavePlate(), [this](QDialog& panel) { Accept(panel); });
    ASSERT_EQ(session.ListFeatures().size(), 1u) << Error();
    PickFile(folder.filePath(QStringLiteral("cover.spark3d")));
    Run("file.save_as");
    Select(LastBody());
    Run("asm.open_part");
    EXPECT_EQ(title, "plate") << Error();
    Run("asm.return");
    EXPECT_EQ(title, "cover") << Error();
}

TEST_F(DesktopDeriveTest, AVersionHasItsOwnMaterialAndAppearance) {
    ASSERT_TRUE(workspace.OpenFile(SavePlate()));
    EXPECT_EQ(Material(), "ABS");
    ASSERT_TRUE(session.ActivateConfiguration("Long").ok);
    workspace.RefreshFromDocument();
    EXPECT_EQ(Material(), "PLA");
    Run("edit.undo");
    EXPECT_EQ(Material(), "ABS");

    // Another material goes to the version that is shown.
    auto* choice = workspace.findChild<QComboBox*>(QStringLiteral("materialChoice"));
    choice->setCurrentText(QStringLiteral("Aluminum 6061-T6"));
    QApplication::processEvents();
    EXPECT_EQ(session.Configurations().Find("Short")->properties.at("material"), "Aluminum 6061-T6");
    EXPECT_EQ(session.Configurations().Find("Long")->properties.at("material"), "PLA");

    // In the table each row has a list of materials, and Appearance is one more column.
    QTimer::singleShot(0, [&]() {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
        ASSERT_NE(dialog, nullptr);
        auto* menu = dialog->findChild<QPushButton*>(QStringLiteral("configurationColumns"))->menu();
        emit menu->aboutToShow();
        for (auto* action : menu->actions()) {
            if (action->text() == QStringLiteral("Appearance")) {
                action->trigger();
                break;
            }
        }
        auto* table = dialog->findChild<QTableWidget*>(QStringLiteral("configurationTable"));
        ASSERT_EQ(table->columnCount(), 5);
        auto* material = qobject_cast<QComboBox*>(table->cellWidget(1, 2));
        ASSERT_NE(material, nullptr);
        EXPECT_EQ(material->currentText(), QStringLiteral("PLA"));
        const int polycarbonate = material->findText(QStringLiteral("Polycarbonate"));
        material->setCurrentIndex(polycarbonate);
        emit material->activated(polycarbonate);
        QApplication::processEvents();
        dialog->accept();
    });
    Click(QStringLiteral("configurationsButton"));
    const auto table = session.Configurations();
    EXPECT_EQ(table.properties, (std::vector<std::string>{"material", "appearance"}));
    EXPECT_EQ(table.Find("Long")->properties.at("material"), "Polycarbonate");
    EXPECT_FALSE(table.Find("Long")->properties.at("appearance").empty());
    EXPECT_NE(table.Find("Long")->properties.at("appearance"), table.Find("Short")->properties.at("appearance"));
}
