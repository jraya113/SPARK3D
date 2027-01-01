// Parts that are made and changed with their assembly around them.
#include "desktop_test_fixture.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/configuration_table.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/package/documents.hpp"

#include <QCheckBox>
#include <QInputMethodEvent>
#include <QLabel>
#include <QListWidget>
#include <QLineEdit>
#include <QTabWidget>
#include <QToolBar>

#include <algorithm>

namespace {

bool IsThere(const QString& document) {
    return spark3d::package::IsThere(document.toStdString());
}

class DesktopInPlaceTest : public DesktopWorkspaceTest {
protected:
    DesktopInPlaceTest() {
        AddBox(100, 100, 10);
        PickFile(assembly);
        Run("file.save_as");
    }

    /// Makes a part on top of the plate. The workspace shows it afterwards.
    void Create(const char* name) {
        Select(Face("body_1", up));
        ClickAndUse(QStringLiteral("createPartButton"), [&](QDialog& panel) {
            panel.findChild<QLineEdit*>(QStringLiteral("partName"))->setText(QString::fromLatin1(name));
            Accept(panel);
        });
    }

    bool ReturnIsShown() {
        auto* tabs = workspace.findChild<QToolBar*>(QStringLiteral("documentTabs"));
        auto* button = tabs->findChild<QToolButton*>(QStringLiteral("returnToButton"));
        const auto actions = tabs->actions();
        return std::any_of(actions.begin(), actions.end(), [&](auto* a) { return tabs->widgetForAction(a) == button && a->isVisible(); });
    }

    const QString assembly = folder.filePath(QStringLiteral("table.SPARK"));
};

} // namespace

TEST_F(DesktopInPlaceTest, APartIsMadeInTheAssembly) {
    Create("leg");
    EXPECT_EQ(title, "leg (in table)") << Error();
    EXPECT_TRUE(session.ListBodies().empty());
    EXPECT_NE(Row("leg in table"), nullptr);
    EXPECT_TRUE(ReturnIsShown());

    AddBox(10, 10, 50); // From the origin of the part
    Run("asm.return");
    EXPECT_EQ(title, "table *") << Error();
    EXPECT_FALSE(ReturnIsShown());
    const auto* ribbon = workspace.findChild<QTabWidget*>(QStringLiteral("InventorRibbon"));
    EXPECT_EQ(ribbon->tabText(ribbon->currentIndex()), "Assemble");
    ASSERT_EQ(session.ListBodies().size(), 2u) << Error();
    const auto leg = session.ListBodies()[1];
    EXPECT_NEAR(leg.volume, 5000, 1e-6);
    EXPECT_NEAR(leg.bounds.min.z, 10, 1e-6) << "it stands on the plate";
    EXPECT_EQ(session.ListFeatures().back().name, "leg:1");
    EXPECT_TRUE(IsThere(assembly + QStringLiteral("/parts/leg.SPARK")));
    EXPECT_EQ(workspace.findChildren<QToolButton*>(QStringLiteral("otherDocumentTab")).size(), 0) << "the tab of the part closes";

    // The name is taken now.
    Create("leg");
    EXPECT_NE(Error().find("already"), std::string::npos) << Error();
}

/// Android's keyboard underlines a word until it is finished. The name counts from its first letter.
TEST_F(DesktopInPlaceTest, AnUnfinishedNameIsAName) {
    const auto complains = [](const QDialog& panel) {
        const auto labels = panel.findChildren<QLabel*>();
        return std::ranges::any_of(labels, [](const auto* label) { return label->text().contains(QStringLiteral("Type a name for the new part")); });
    };
    Select(Face("body_1", up));
    ClickAndUse(QStringLiteral("createPartButton"), [&](QDialog& panel) {
        auto* name = panel.findChild<QLineEdit*>(QStringLiteral("partName"));
        name->clear();
        QTest::qWait(300);
        EXPECT_TRUE(complains(panel));
        QInputMethodEvent typing(QStringLiteral("leg"), {});
        QCoreApplication::sendEvent(name, &typing);
        QTest::qWait(300);
        EXPECT_FALSE(complains(panel));
        QInputMethodEvent finished;
        finished.setCommitString(QStringLiteral("leg"));
        QCoreApplication::sendEvent(name, &finished);
        Accept(panel);
    });
    EXPECT_EQ(title, "leg (in table)") << Error();
}

TEST_F(DesktopInPlaceTest, TheVersionThatIsPlacedIsEdited) {
    Create("bar");
    ASSERT_TRUE(session.SetGlobalParameter("Length", "20").ok);
    FeatureNode f;
    f.type = FeatureType::Box;
    f.parameters = {{"dx", 20}, {"dy", 5}, {"dz", 5}};
    f.formulas = {{"dx", "Length"}};
    ASSERT_TRUE(session.AddFeature(f).ok);
    spark3d::document::ConfigurationTable table;
    table.parameters = {"Length"};
    table.rows = {{"Short", {{"Length", "20"}}, {}}, {"Long", {{"Length", "40"}}, {}}};
    table.active = "Short";
    ASSERT_TRUE(session.SetConfigurations(table).ok);
    workspace.RefreshFromDocument();
    Run("asm.return");
    ASSERT_EQ(session.ListBodies().size(), 2u) << Error();

    auto placed = session.ListFeatures().back();
    placed.componentConfiguration = "Long";
    spark3d::document::ComponentLibrary library;
    placed.component = library.Load(placed);
    ASSERT_TRUE(session.UpdateFeature(placed).ok);
    workspace.RefreshFromDocument();
    Select(LastBody());
    Click(QStringLiteral("editInPlaceButton"));
    EXPECT_EQ(session.Configurations().active, "Long") << Error();
    ASSERT_TRUE(session.SetGlobalParameter("Length", "60").ok);
    Run("asm.return");
    EXPECT_NEAR(Volume(LastBody()), 60 * 25, 1e-6) << Error();
    const auto saved = spark3d::document::LoadDocument((assembly + QStringLiteral("/parts/bar.SPARK")).toStdString());
    EXPECT_EQ(saved.value.configurations.active, "Short") << "the file still shows its own version";
    EXPECT_EQ(saved.value.configurations.Find("Long")->parameters.at("Length"), "60");
}

TEST_F(DesktopInPlaceTest, ABodyBecomesAPart) {
    const auto body = AddBox(20, 20, 20, {200, 0, 0});
    Select(body);
    ClickAndUse(QStringLiteral("makePartButton"), [&](QDialog& panel) {
        panel.findChild<QLineEdit*>(QStringLiteral("partName"))->setText(QStringLiteral("cube"));
        Accept(panel);
    });
    ASSERT_EQ(session.ListFeatures().size(), 2u) << Error();
    const auto made = session.ListFeatures().back();
    EXPECT_EQ(made.type, FeatureType::Component);
    EXPECT_EQ(made.name, "cube:1");
    EXPECT_NEAR(session.ListBodies().back().bounds.min.x, 200, 1e-6);
    EXPECT_NE(status.find("with its features"), std::string::npos) << status;

    // The new part is one like any other.
    Select(LastBody());
    Click(QStringLiteral("editInPlaceButton"));
    EXPECT_EQ(title, "cube (in table)") << Error();
    EXPECT_EQ(session.ListFeatures().size(), 1u);
    Click(QStringLiteral("surroundingsButton"));
    EXPECT_NE(status.find("Only the part"), std::string::npos) << status;
    Click(QStringLiteral("surroundingsButton"));
    Run("asm.return");
    EXPECT_EQ(title, "table *") << Error();
    Click(QStringLiteral("surroundingsButton"));
    EXPECT_NE(Error().find("while you edit"), std::string::npos) << Error();
}

TEST_F(DesktopInPlaceTest, BodiesBecomeLinkedPartsInAnAssembly) {
    Run("file.new");
    ASSERT_TRUE(session.SetGlobalParameter("size", "20").ok);
    AddBox(20, 20, 20);
    AddBox(10, 10, 10, {50, 0, 0});
    const QString layout = folder.filePath(QStringLiteral("layout.SPARK"));
    PickFile(layout);
    Run("file.save_as");
    const auto make = [&](const std::function<void(QDialog&)>& act) {
        bool done = false;
        QTimer::singleShot(0, [&]() {
            auto* panel = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            panel = panel ? panel : workspace.findChild<QDialog*>(QStringLiteral("commandPanel"));
            ASSERT_NE(panel, nullptr);
            act(*panel);
            done = true;
        });
        Click(QStringLiteral("makeComponentsButton"));
        EXPECT_TRUE(done);
    };
    make([](QDialog& panel) {
        auto* bodies = panel.findChild<QListWidget*>(QStringLiteral("bodies"));
        ASSERT_EQ(bodies->count(), 2);
        auto* all = panel.findChild<QCheckBox*>(QStringLiteral("allBodies"));
        ASSERT_NE(all, nullptr);
        all->setChecked(false);
        EXPECT_EQ(bodies->item(1)->checkState(), Qt::Unchecked);
        all->setChecked(true);
        EXPECT_EQ(bodies->item(1)->checkState(), Qt::Checked);
        bodies->item(0)->setText(QStringLiteral("Base"));
        bodies->item(1)->setText(QStringLiteral("base"));
        auto* ok = panel.findChild<QPushButton*>(QStringLiteral("okButton"));
        ok->click();
        EXPECT_TRUE(panel.findChild<QLabel*>(QStringLiteral("panelMessage"))->text().contains(QStringLiteral("named base"))) << "two files with one name";
        bodies->item(1)->setText(QStringLiteral("Lid"));
        panel.findChild<QListWidget*>(QStringLiteral("parameters"))->item(0)->setCheckState(Qt::Checked);
        ok->click();
    });
    EXPECT_EQ(title, "layout Assembly (in layout)") << Error();
    ASSERT_EQ(session.ListBodies().size(), 2u);
    EXPECT_NEAR(session.ListBodies()[1].bounds.min.x, 50.0, 1e-6);
    EXPECT_TRUE(IsThere(layout + QStringLiteral("/parts/Lid.SPARK")));

    // The first part changes, and the assembly shows it.
    ASSERT_TRUE(workspace.OpenInTab(layout));
    auto lid = session.ListFeatures().at(1);
    lid.parameters["dz"] = 30.0;
    ASSERT_TRUE(session.UpdateFeature(lid).ok);
    Run("file.save");
    ASSERT_TRUE(workspace.OpenInTab(layout + QStringLiteral("/parts/layout Assembly.SPARK")));
    Click(QStringLiteral("updateComponentsButton"));
    EXPECT_NEAR(session.ListBodies()[1].volume, 3000.0, 1e-6) << Error();
}

TEST_F(DesktopInPlaceTest, AnUnsavedAssemblyHasNoPlaceForParts) {
    Run("file.new");
    Click(QStringLiteral("createPartButton"));
    EXPECT_NE(Error().find("Save the assembly first"), std::string::npos) << Error();
}
