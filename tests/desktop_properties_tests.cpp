// The windows for parameters and forms, and properties in the title block.
#include "desktop_test_fixture.hpp"

#include "spark3d/document/input_form.hpp"
#include "spark3d/document/parameter_notes.hpp"
#include "spark3d/document/project_properties.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QInputDialog>
#include <QListWidget>
#include <QMenu>
#include <QSlider>
#include <QTableWidget>

namespace {

using namespace spark3d::document;

class DesktopPropertiesTest : public DesktopWorkspaceTest {
protected:
    DesktopPropertiesTest() {
        EXPECT_TRUE(session.SetGlobalParameter("width", "40").ok);
        EXPECT_TRUE(session.SetGlobalParameter("depth", "10").ok);
        FeatureNode f;
        f.type = FeatureType::Box;
        f.name = "Block1";
        f.parameters = {{"dx", 40.0}, {"dy", 10.0}, {"dz", 10.0}};
        f.formulas = {{"dx", "width"}, {"dy", "depth"}};
        const auto added = session.AddFeature(f);
        body = added.affectedBodyIds.at(0);
        block = added.affectedFeatureIds.at(0);
        workspace.RefreshFromDocument();
    }

    void Use(const char* button, const std::function<void(QDialog&)>& act) {
        bool done = false;
        QTimer::singleShot(0, [&]() {
            auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            ASSERT_NE(dialog, nullptr);
            act(*dialog);
            if (dialog->isVisible()) {
                dialog->reject();
            }
            done = true;
        });
        Click(QString::fromLatin1(button));
        EXPECT_TRUE(done);
    }

    template <typename T>
    static T& Part(QWidget& window, const char* name) {
        auto* found = window.findChild<T*>(QString::fromLatin1(name));
        EXPECT_NE(found, nullptr) << name;
        return *found;
    }

    /// Runs what waits, and removes the fields that were replaced.
    static void Settle() {
        QApplication::processEvents();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QApplication::processEvents();
    }

    static FormItem Item(FormItem::Kind kind, const std::string& target, const std::string& label = {}) {
        FormItem item;
        item.kind = kind;
        item.target = target;
        item.label = label;
        return item;
    }

    QDialog* OpenForm() {
        Settle();
        for (auto* window : workspace.findChildren<QDialog*>(QStringLiteral("inputForm"))) {
            if (window->isVisible()) {
                return window;
            }
        }
        return nullptr;
    }

    std::string body;
    std::string block;
};

} // namespace

TEST_F(DesktopPropertiesTest, ParametersHaveNotesAndAFilter) {
    Use("parametersButton", [&](QDialog& dialog) {
        auto& table = Part<QTableWidget>(dialog, "parameterTable");
        ASSERT_EQ(table.rowCount(), 2);
        ASSERT_EQ(table.item(1, 0)->text(), QStringLiteral("width"));
        table.item(1, 3)->setCheckState(Qt::Checked);
        QApplication::processEvents();
        table.item(1, 5)->setText(QStringLiteral("Along the wall"));
        QApplication::processEvents();
        table.item(0, 4)->setCheckState(Qt::Checked);
        QApplication::processEvents();
        auto& filter = Part<QComboBox>(dialog, "parameterFilter");
        filter.setCurrentIndex(1);
        EXPECT_TRUE(table.isRowHidden(0));
        EXPECT_FALSE(table.isRowHidden(1));
        filter.setCurrentIndex(0);
        Part<QLineEdit>(dialog, "parameterSearch").setText(QStringLiteral("WALL"));
        EXPECT_TRUE(table.isRowHidden(0));
        EXPECT_FALSE(table.isRowHidden(1));
        EXPECT_TRUE(table.item(1, 0)->toolTip().contains(QStringLiteral("Block1")));
    });
    const auto notes = ReadParameterNotes(session);
    EXPECT_TRUE(notes.at("width").isKey);
    EXPECT_EQ(notes.at("width").comment, "Along the wall");
    EXPECT_TRUE(notes.at("depth").isExported);
    EXPECT_EQ(TextOf(PropertiesOf(session), "depth"), "10");
}

TEST_F(DesktopPropertiesTest, AParameterTakesOneOfItsValues) {
    Use("parametersButton", [&](QDialog& dialog) {
        auto& table = Part<QTableWidget>(dialog, "parameterTable");
        table.setCurrentCell(1, 0);
        QTimer::singleShot(0, []() {
            auto* input = qobject_cast<QInputDialog*>(QApplication::activeModalWidget());
            ASSERT_NE(input, nullptr);
            input->setTextValue(QStringLiteral("40\n\n1 in\ndepth * 8"));
            input->accept();
        });
        Part<QPushButton>(dialog, "parameterChoices").click();
        auto* list = qobject_cast<QComboBox*>(table.cellWidget(1, 1));
        ASSERT_NE(list, nullptr);
        ASSERT_EQ(list->count(), 3);
        EXPECT_EQ(list->currentIndex(), 0);
        emit list->activated((list->setCurrentIndex(2), 2));
        QApplication::processEvents();
        EXPECT_EQ(table.item(1, 2)->text(), QStringLiteral("80"));
    });
    EXPECT_NEAR(Volume(body), 8000.0, 1e-6);
}

TEST_F(DesktopPropertiesTest, SizesOfTheModelAreChangedAndNamed) {
    Use("parametersButton", [&](QDialog& dialog) {
        auto& table = Part<QTableWidget>(dialog, "modelTable");
        int row = 0;
        while (row < table.rowCount() && table.item(row, 2)->text() != QStringLiteral("10")) {
            ++row;
        }
        ASSERT_LT(row, table.rowCount()) << "the height is a plain number";
        table.item(row, 2)->setText(QStringLiteral("depth * 2"));
        QApplication::processEvents();
        EXPECT_NEAR(Volume(body), 8000.0, 1e-6);
        table.item(row, 1)->setText(QStringLiteral("height"));
        QApplication::processEvents();
        EXPECT_EQ(Part<QLabel>(dialog, "parameterProblem").text(), QString());
        EXPECT_EQ(table.item(row, 1)->text(), QStringLiteral("height"));
    });
    EXPECT_EQ(session.GetFeature(block)->formulas.at("dz"), "height");
    EXPECT_NEAR(Volume(body), 8000.0, 1e-6);
}

TEST_F(DesktopPropertiesTest, AFormIsMadeAndUsed) {
    ASSERT_TRUE(StoreParameterNotes(session, {{"width", {"", true, false, {}}}}).ok);
    Use("formsButton", [&](QDialog& dialog) {
        Part<QPushButton>(dialog, "addForm").click();
        auto& items = Part<QTableWidget>(dialog, "formItems");
        ASSERT_EQ(items.rowCount(), 1) << "the key parameter";
        auto& kind = Part<QComboBox>(dialog, "kind0");
        emit kind.activated((kind.setCurrentIndex(1), 1)); // Slider
        Part<QDoubleSpinBox>(dialog, "sliderLow").setValue(20.0);
        Part<QDoubleSpinBox>(dialog, "sliderHigh").setValue(60.0);
        Part<QDoubleSpinBox>(dialog, "sliderStep").setValue(5.0);
        items.item(0, 2)->setText(QStringLiteral("Width"));
        auto* menu = Part<QPushButton>(dialog, "addField").menu();
        emit menu->aboutToShow();
        for (auto* action : menu->actions()) {
            if (action->text() == QStringLiteral("Button")) {
                action->trigger();
                break;
            }
        }
        ASSERT_EQ(items.rowCount(), 2);
        auto& settings = Part<QLineEdit>(dialog, "buttonSettings");
        settings.setText(QStringLiteral("width"));
        EXPECT_FALSE(Part<QLabel>(dialog, "formsMessage").text().isEmpty());
        settings.setText(QStringLiteral("width = 50; depth = width / 5"));
        EXPECT_TRUE(Part<QLabel>(dialog, "formsMessage").text().isEmpty());
        Part<QPushButton>(dialog, "openForm").click();
        EXPECT_FALSE(dialog.isVisible());
    });
    auto* form = OpenForm();
    ASSERT_NE(form, nullptr);
    auto& slider = Part<QSlider>(*form, "field0");
    EXPECT_EQ(slider.maximum(), 8);
    EXPECT_EQ(slider.value(), 4);
    slider.setValue(2);
    Settle();
    EXPECT_NEAR(Volume(body), 3000.0, 1e-6);
    Part<QPushButton>(*form, "field1").click();
    Settle();
    EXPECT_NEAR(Volume(body), 5000.0, 1e-6);
    EXPECT_EQ(Part<QSlider>(*form, "field0").value(), 6) << "the form shows the new value";
    EXPECT_EQ(session.ListGlobalParameters().size(), 2u);
}

TEST_F(DesktopPropertiesTest, AFormChangesPropertiesAndFeatures) {
    InputForm made{"Order", {Item(FormItem::Kind::Text, "", "Fill this in"), Item(FormItem::Kind::Value, "depth"),
                             Item(FormItem::Kind::Property, "Vendor"), Item(FormItem::Kind::Include, block), Item(FormItem::Kind::Value, "gone")},
                   true};
    ASSERT_TRUE(StoreForms(session, {made}).ok);
    workspace.OpenFormsOfDocument();
    auto* form = OpenForm();
    ASSERT_NE(form, nullptr);
    const auto type = [&](const char* name, const char* text) {
        auto& line = Part<QLineEdit>(*form, name);
        line.setText(QString::fromLatin1(text));
        emit line.editingFinished();
        Settle();
    };
    type("field1", "nonsense +");
    EXPECT_TRUE(Part<QLabel>(*form, "formMessage").isVisible());
    EXPECT_EQ(Part<QLineEdit>(*form, "field1").text(), QStringLiteral("10")) << "put back";
    type("field1", "20");
    EXPECT_FALSE(Part<QLabel>(*form, "formMessage").isVisible());
    EXPECT_NEAR(Volume(body), 8000.0, 1e-6);
    type("field2", "Acme");
    EXPECT_EQ(TextOf(PropertiesOf(session), "Vendor"), "Acme");
    Part<QCheckBox>(*form, "field3").click();
    Settle();
    EXPECT_TRUE(session.ListBodies().empty());
    ASSERT_TRUE(StoreForms(session, {}).ok);
    emit workspace.DocumentMutated();
    EXPECT_EQ(OpenForm(), nullptr) << "closes when the document has it no more";
}

TEST_F(DesktopPropertiesTest, ParametersAreShownAndTypedInInches) {
    ASSERT_TRUE(session.SetGlobalParameter("depth", "25.4").ok);
    ASSERT_TRUE(session.SetGlobalParameter("tilt", "30").ok);
    ASSERT_TRUE(session.SetGlobalParameter("width", "depth + 12.7").ok);
    ASSERT_TRUE(SetUnit(session, LengthUnit::Inch).ok);
    Use("parametersButton", [&](QDialog& dialog) {
        auto& table = Part<QTableWidget>(dialog, "parameterTable");
        ASSERT_EQ(table.rowCount(), 3);
        const auto row = [&](const char* name) {
            int at = 0;
            while (at + 1 < table.rowCount() && table.item(at, 0)->text() != QLatin1String(name)) {
                ++at;
            }
            return at;
        };
        const auto text = [&](const char* name, int column) { return table.item(row(name), column)->text().toStdString(); };
        const auto type = [&](const char* name, const char* typed) {
            table.item(row(name), 1)->setText(QString::fromLatin1(typed));
            QApplication::processEvents();
        };
        EXPECT_EQ(text("depth", 1), "1 in");
        EXPECT_EQ(text("depth", 2), "1");
        EXPECT_EQ(text("width", 1), "depth + 0.5 in");
        EXPECT_EQ(text("width", 2), "1.5");
        type("depth", "2");
        EXPECT_NEAR(Volume(body), 63.5 * 50.8 * 10.0, 1e-6) << "a number without a unit is in inches";
        type("width", "depth + 1");
        EXPECT_NEAR(Volume(body), 76.2 * 50.8 * 10.0, 1e-6);
        type("depth", "10 mm");
        EXPECT_NEAR(Volume(body), 35.4 * 10.0 * 10.0, 1e-6);

        // Nothing uses this one, so it counts as a length until somebody says what it is.
        EXPECT_EQ(text("tilt", 1), "1.1811 in");
        const auto steps = session.ContentId();
        auto& unit = Part<QComboBox>(dialog, "unit.tilt");
        emit unit.activated((unit.setCurrentIndex(1), 1));
        QApplication::processEvents();
        EXPECT_NE(session.ContentId(), steps);
        EXPECT_EQ(text("tilt", 1), "30");
        type("tilt", "45");
        EXPECT_NEAR(session.EvaluateFormula("tilt").value, 45.0, 1e-9);

        auto& model = Part<QTableWidget>(dialog, "modelTable");
        bool hasHeight = false;
        for (int i = 0; i < model.rowCount(); ++i) {
            hasHeight = hasHeight || model.item(i, 3)->text() == QStringLiteral("0.3937 in");
        }
        EXPECT_TRUE(hasHeight);
        Part<QPushButton>(dialog, "addParameter").click();
        EXPECT_EQ(text("p1", 1), "1 in");
    });
    ASSERT_TRUE(SetUnit(session, LengthUnit::Millimeter).ok);
    EXPECT_NEAR(Volume(body), 35.4 * 10.0 * 10.0, 1e-6) << "the unit never changes the part";
}

TEST_F(DesktopPropertiesTest, FormsAreInInches) {
    FormItem slider = Item(FormItem::Kind::Slider, "width");
    slider.low = 25.4;
    slider.high = 76.2;
    slider.step = 12.7;
    FormItem button = Item(FormItem::Kind::Button, "", "Small");
    button.set = {{"depth", "10"}};
    ASSERT_TRUE(StoreForms(session, {{"Order", {slider, Item(FormItem::Kind::Value, "depth"), button}, true}}).ok);
    ASSERT_TRUE(SetUnit(session, LengthUnit::Inch).ok);
    workspace.OpenFormsOfDocument();
    auto* form = OpenForm();
    ASSERT_NE(form, nullptr);
    Part<QSlider>(*form, "field0").setValue(4);
    Settle();
    EXPECT_NEAR(Volume(body), 76.2 * 10.0 * 10.0, 1e-6);
    auto* depth = &Part<QLineEdit>(*form, "field1");
    EXPECT_EQ(depth->text(), QStringLiteral("0.3937 in"));
    emit depth->editingFinished(); // Nobody has typed, and the text is rounded.
    Settle();
    EXPECT_NEAR(Volume(body), 7620.0, 1e-6);
    depth = &Part<QLineEdit>(*form, "field1");
    depth->setText(QStringLiteral("1/2"));
    emit depth->editingFinished();
    Settle();
    EXPECT_NEAR(Volume(body), 76.2 * 12.7 * 10.0, 1e-6);
    Use("formsButton", [&](QDialog& dialog) {
        auto& items = Part<QTableWidget>(dialog, "formItems");
        items.setCurrentCell(0, 1);
        EXPECT_NEAR(Part<QDoubleSpinBox>(dialog, "sliderHigh").value(), 3.0, 1e-9);
        Part<QDoubleSpinBox>(dialog, "sliderHigh").setValue(4.0);
        items.setCurrentCell(2, 1);
        auto& settings = Part<QLineEdit>(dialog, "buttonSettings");
        EXPECT_EQ(settings.text(), QStringLiteral("depth = 0.3937 in"));
        settings.setText(settings.text() + QStringLiteral("; width = 2"));
        Part<QPushButton>(dialog, "saveForms").click();
    });
    const auto items = ReadForms(session).at(0).items;
    EXPECT_NEAR(items.at(0).high, 101.6, 1e-9);
    EXPECT_NEAR(items.at(0).low, 25.4, 1e-9);
    EXPECT_EQ(items.at(2).set, (std::vector<ParameterInput>{{"depth", "10"}, {"width", "50.8"}})) << "what was not typed keeps its digits";
}

TEST_F(DesktopPropertiesTest, VersionsAreInInches) {
    ConfigurationTable versions;
    versions.parameters = {"width"};
    versions.rows = {{"Short", {{"width", "40"}}, {}}, {"Long", {{"width", "depth + 25.4"}}, {}}};
    versions.active = "Short";
    ASSERT_TRUE(session.SetConfigurations(versions).ok);
    ASSERT_TRUE(SetUnit(session, LengthUnit::Inch).ok);
    Use("configurationsButton", [&](QDialog& dialog) {
        auto& table = Part<QTableWidget>(dialog, "configurationTable");
        EXPECT_EQ(table.item(0, 1)->text(), QStringLiteral("1.5748 in"));
        EXPECT_EQ(table.item(1, 1)->text(), QStringLiteral("depth + 1 in"));
        table.item(0, 1)->setText(QStringLiteral("2"));
        QApplication::processEvents();
        Part<QPushButton>(dialog, "checkConfigurations").click();
        EXPECT_TRUE(table.item(0, 2)->text().startsWith(QStringLiteral("2 × 0.393701 × 0.393701 in"))) << table.item(0, 2)->text().toStdString();
    });
    EXPECT_NEAR(Volume(body), 5080.0, 1e-6);
}
