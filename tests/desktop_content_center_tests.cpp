// Materials, search and the user's own parts in the Content Center.
#include "custom_part_files.hpp"
#include "custom_part_form.hpp"
#include "custom_parts_window.hpp"
#include "desktop_test_fixture.hpp"
#include "file_path.hpp"
#include "settings.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/custom_parts.hpp"
#include "spark3d/generators/library.hpp"

#include <QCompleter>
#include <QTemporaryDir>
#include <QTreeWidget>

#include <set>

namespace {

using spark3d::document::CustomPart;
using spark3d::ui::desktop::CustomPartForm;
using spark3d::ui::desktop::CustomParts;
using spark3d::ui::desktop::CustomPartsWindow;
using spark3d::ui::desktop::SetCustomPartsPlace;
using spark3d::ui::desktop::SetLastCustomPart;

class DesktopContentCenterTest : public DesktopWorkspaceTest {
protected:
    /// Settings of their own, so that those of whoever runs the tests stay as they are.
    DesktopContentCenterTest() { QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, own.path()); }

    static QComboBox* Choice(QDialog& panel, const char* name) { return panel.findChild<QComboBox*>(QString::fromLatin1(name)); }
    static void Choose(QDialog& panel, const char* name, const QVariant& data) {
        const int index = Choice(panel, name)->findData(data);
        ASSERT_GE(index, 0) << name << " has no " << data.toString().toStdString();
        Choice(panel, name)->setCurrentIndex(index);
    }
    static QString Facts(QDialog& panel) { return panel.findChild<QLabel*>(QStringLiteral("partFacts"))->text(); }

    CustomPart AddClip() {
        CustomPart part;
        part.name = "Clip";
        part.process = "Sheet metal";
        part.number = "A-100";
        part.supplier = "Shop";
        const auto added = CustomParts().Add(session.ExportState(), part, *spark3d::materials::Find("aluminum-6061-t6"), false);
        EXPECT_TRUE(added) << added.error;
        return added.value;
    }
    /// Fills the form that the window opens next.
    static void FillForm(const std::function<void(CustomPartForm&)>& fill) {
        QTimer::singleShot(0, [fill]() {
            auto* form = qobject_cast<CustomPartForm*>(QApplication::activeModalWidget());
            ASSERT_NE(form, nullptr);
            fill(*form);
        });
    }
    static void Press(QDialog& window, const char* button) { window.findChild<QPushButton*>(QString::fromLatin1(button))->click(); }

    QTemporaryDir own;
};

TEST_F(DesktopContentCenterTest, APartIsMadeOfTheChosenMaterial) {
    ClickAndUse(QStringLiteral("fastenerButton"), [&](QDialog& panel) {
        Choose(panel, "family", QStringLiteral("iso-4017"));
        Choose(panel, "size", QStringLiteral("M8"));
        QCoreApplication::processEvents();
        EXPECT_EQ(Choice(panel, "partMaterial")->currentIndex(), 0);
        Choose(panel, "partMaterial", QStringLiteral("titanium-ti-6al-4v"));
        // It stays for the next kind of part that is made of it too.
        Choose(panel, "family", QStringLiteral("iso-4762"));
        EXPECT_EQ(Choice(panel, "partMaterial")->currentData().toString(), QStringLiteral("titanium-ti-6al-4v"));
        QTest::qWait(300);
        EXPECT_TRUE(Facts(panel).contains(QStringLiteral("Density 44"))) << Facts(panel).toStdString();
        EXPECT_TRUE(Facts(panel).contains(QStringLiteral("Mass:"))) << Facts(panel).toStdString();
        Accept(panel);
    });
    ExpectAdded(FeatureType::Component, 1);
    const auto f = session.ListFeatures().at(0);
    EXPECT_NE(f.componentFile.find("&material=titanium-ti-6al-4v"), std::string::npos) << f.componentFile;
    EXPECT_EQ(f.component->properties.at("material"), spark3d::materials::Find("titanium-ti-6al-4v")->name);
}

TEST_F(DesktopContentCenterTest, FindGoesToAnyTypeByItsName) {
    ClickAndUse(QStringLiteral("fastenerButton"), [&](QDialog& panel) {
        auto* find = panel.findChild<QLineEdit*>(QStringLiteral("findPart"));
        ASSERT_NE(find, nullptr);
        auto* completer = find->completer();
        completer->setCompletionPrefix(QStringLiteral("as568"));
        ASSERT_EQ(completer->completionCount(), 1);
        emit completer->activated(completer->currentCompletion());
        QCoreApplication::processEvents();
        EXPECT_EQ(Choice(panel, "units")->currentIndex(), 1);
        EXPECT_EQ(Choice(panel, "family")->currentData().toString(), QStringLiteral("o-ring-as568"));
        EXPECT_TRUE(find->text().isEmpty());
        std::set<QString> all;
        for (int i = 0; i < completer->model()->rowCount(); ++i) {
            const QString name = completer->model()->index(i, 0).data().toString();
            EXPECT_TRUE(all.insert(name).second) << name.toStdString() << " is there twice";
        }
        panel.reject();
    });
}

TEST_F(DesktopContentCenterTest, AHoleSaysNothingAboutTheSizeOfAnExtrusion) {
    const auto plate = AddBox(60, 60, 12);
    Select(Face(plate, {0, 0, 1}));
    ClickAndAccept(QStringLiteral("holeButton"), {{"diameter", 9}, {"extent", 1}});
    ClickAndUse(QStringLiteral("fastenerButton"), [&](QDialog& panel) {
        Choose(panel, "group", static_cast<int>(spark3d::generators::LibraryGroup::Extrusions));
        const auto size = Choice(panel, "size")->currentData();
        for (const auto& edge : session.ListEdges(plate)) {
            if (edge.info.radius > 0.0 && edge.info.center.z > 11.0) {
                Select(edge.id);
            }
        }
        EXPECT_EQ(Choice(panel, "size")->currentData(), size);
        panel.reject();
    });
}

TEST_F(DesktopContentCenterTest, AHobbyPartIsFoundByItsModelAndShowsWhatItsMakerSays) {
    ClickAndUse(QStringLiteral("fastenerButton"), [&](QDialog& panel) {
        Choice(panel, "units")->setCurrentIndex(1);
        auto* find = panel.findChild<QLineEdit*>(QStringLiteral("findPart"));
        ASSERT_NE(find, nullptr);
        auto* completer = find->completer();
        completer->setCompletionPrefix(QStringLiteral("HS-422"));
        ASSERT_EQ(completer->completionCount(), 1);
        emit completer->activated(completer->currentCompletion());
        QCoreApplication::processEvents();
        EXPECT_EQ(Choice(panel, "units")->currentIndex(), 1); // Hobby parts are there with both units.
        EXPECT_EQ(Choice(panel, "family")->currentData().toString(), QStringLiteral("hobby-servo-hitec"));
        EXPECT_EQ(Choice(panel, "size")->currentData().toString(), QStringLiteral("HS-422"));
        QTest::qWait(300);
        EXPECT_TRUE(Facts(panel).contains(QStringLiteral("Mass: 45.5 g"))) << Facts(panel).toStdString();
        EXPECT_TRUE(Facts(panel).contains(QStringLiteral("3.9 kg cm"))) << Facts(panel).toStdString();
        EXPECT_TRUE(Facts(panel).contains(QStringLiteral("Source: https://"))) << Facts(panel).toStdString();
        Accept(panel);
    });
    ExpectAdded(FeatureType::Component, 1);
    EXPECT_EQ(session.ListFeatures().at(0).componentFile, "library:hobby-servo-hitec?size=HS-422");
}

TEST_F(DesktopContentCenterTest, ACustomPartIsPlacedWithItsMaterial) {
    AddBox(20, 10, 2);
    const auto clip = AddClip();
    ASSERT_TRUE(session.Undo().ok);
    ClickAndUse(QStringLiteral("fastenerButton"), [&](QDialog& panel) {
        Choose(panel, "group", 1000);
        EXPECT_EQ(Choice(panel, "family")->currentText(), QStringLiteral("Sheet metal"));
        EXPECT_EQ(Choice(panel, "size")->currentText(), QStringLiteral("Clip (A-100)"));
        EXPECT_TRUE(Choice(panel, "units")->isHidden());
        EXPECT_TRUE(Choice(panel, "partMaterial")->isHidden());
        QTest::qWait(300);
        EXPECT_TRUE(Facts(panel).contains(QStringLiteral("Supplier: Shop"))) << Facts(panel).toStdString();
        EXPECT_TRUE(Facts(panel).contains(QStringLiteral("Mass: 1.08 g"))) << Facts(panel).toStdString();
        // A standard part and back
        Choose(panel, "group", static_cast<int>(spark3d::generators::LibraryGroup::Nuts));
        EXPECT_FALSE(Choice(panel, "partMaterial")->isHidden());
        EXPECT_NE(spark3d::generators::FindLibraryFamily(Choice(panel, "family")->currentData().toString().toStdString()), nullptr);
        Choose(panel, "group", 1000);
        Accept(panel);
    });
    ExpectAdded(FeatureType::Component, 1);
    const auto f = session.ListFeatures().at(0);
    EXPECT_EQ(f.componentFile, spark3d::document::ComponentFileName(CustomParts().PathOf(clip)));
    EXPECT_EQ(f.component->properties.at("material"), spark3d::materials::Find("aluminum-6061-t6")->name);
    EXPECT_NEAR(session.ListBodies().at(0).bounds.SizeX(), 20.0, 1.0e-6);
    ClickAndUse(QStringLiteral("fastenerButton"), [&](QDialog& panel) {
        EXPECT_EQ(Choice(panel, "size")->currentText(), QStringLiteral("Clip (A-100)")) << "The next one starts with the same part";
        panel.reject();
    });
}

TEST_F(DesktopContentCenterTest, TheWindowAddsChangesAndRemovesParts) {
    AddBox(20, 10, 2);
    CustomPartsWindow window(workspace);
    auto* list = window.findChild<QTreeWidget*>(QStringLiteral("customPartList"));
    const auto message = [&]() { return window.findChild<QLabel*>(QStringLiteral("customPartMessage"))->text().toStdString(); };
    EXPECT_EQ(list->topLevelItemCount(), 0);
    EXPECT_FALSE(window.findChild<QPushButton*>(QStringLiteral("editCustomPart"))->isEnabled());

    FillForm([](CustomPartForm& form) {
        const auto type = [&](const char* name, const QString& text) { form.findChild<QLineEdit*>(QString::fromLatin1(name))->setText(text); };
        const auto ok = [&]() { form.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click(); };
        const auto problem = [&]() { return form.findChild<QLabel*>(QStringLiteral("customProblem"))->text().toStdString(); };
        type("customName", QStringLiteral("Bracket"));
        ok();
        EXPECT_NE(problem().find("how the part is made"), std::string::npos) << problem();
        form.findChild<QComboBox*>(QStringLiteral("customProcess"))->setCurrentText(QStringLiteral("Hydroforming"));
        type("customMaterial", QStringLiteral("Unobtainium"));
        ok();
        EXPECT_NE(problem().find("Unobtainium"), std::string::npos) << problem();
        type("customMaterial", QStringLiteral("Aluminum 6061-T6"));
        type("customMaterial", QString::fromStdString(spark3d::materials::Find("aluminum-6061-t6")->name));
        ok();
        EXPECT_EQ(form.result(), QDialog::Accepted) << problem();
    });
    Press(window, "addOpenPart");
    ASSERT_EQ(list->topLevelItemCount(), 1) << message();
    EXPECT_EQ(list->topLevelItem(0)->text(0), QStringLiteral("Hydroforming"));
    ASSERT_EQ(CustomParts().List().value.size(), 1U);
    EXPECT_EQ(CustomParts().List().value[0].material, spark3d::materials::Find("aluminum-6061-t6")->name);
    EXPECT_EQ(list->selectedItems().size(), 1) << "The new part is selected";

    FillForm([](CustomPartForm& form) {
        form.findChild<QLineEdit*>(QStringLiteral("customNumber"))->setText(QStringLiteral("B-2"));
        form.findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Ok)->click();
    });
    Press(window, "editCustomPart");
    EXPECT_EQ(CustomParts().List().value[0].number, "B-2") << message();

    Answer(QMessageBox::Yes);
    Press(window, "removeCustomPart");
    EXPECT_EQ(list->topLevelItemCount(), 0) << message();
}

TEST_F(DesktopContentCenterTest, APartDoesNotGoIntoItself) {
    AddBox(20, 10, 2);
    const auto clip = AddClip();
    const QString file = QString::fromStdString(spark3d::document::ComponentFileName(CustomParts().PathOf(clip)));
    ASSERT_TRUE(workspace.OpenFile(file)) << Error();
    const auto before = session.ListFeatures().size();
    ClickAndUse(QStringLiteral("fastenerButton"), [&](QDialog& panel) {
        Choose(panel, "group", 1000);
        Accept(panel);
    });
    EXPECT_NE(Error().find("cannot be placed in itself"), std::string::npos) << Error();
    EXPECT_EQ(session.ListFeatures().size(), before);
}

} // namespace
