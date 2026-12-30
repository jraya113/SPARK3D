// The CAM tab: setups in the document, their panels, the simulator, and saving programs.
#include "desktop_test_fixture.hpp"
#include "machining_controller.hpp"
#include "settings.hpp"
#include "spark3d/viewport/viewport_widget.hpp"
#include "tool_table_dialog.hpp"

#include <QListWidget>
#include <QProgressDialog>
#include <QSlider>
#include <QTabWidget>

#include <vtkRenderWindow.h>

namespace {

using namespace spark3d::machining;
using spark3d::ui::desktop::MachiningController;
using spark3d::ui::desktop::ToolTableDialog;
using spark3d::viewport::ViewportWidget;

class DesktopMachiningTest : public DesktopWorkspaceTest {
protected:
    /// Settings of their own, so that the machines of whoever runs the tests stay as they are.
    DesktopMachiningTest() { QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path()); }

    MachiningPlan Plan() const {
        const auto read = PlanFromJson(session.Record(kMachiningRecord));
        EXPECT_TRUE(read) << read.error;
        return read.value;
    }
    void Store(const MachiningPlan& plan) {
        ASSERT_TRUE(session.SetRecord(kMachiningRecord, ToJson(plan)).ok);
        workspace.RefreshFromDocument();
        Click(QStringLiteral("openCamButton"));
    }
    QTreeWidget& Tree() { return *workspace.findChild<QTreeWidget*>(QStringLiteral("camTree")); }
    static QString Text(const QDialog& panel, const char* name) { return panel.findChild<QLabel*>(QString::fromLatin1(name))->text(); }

    /// A box of 30 x 20 x 8 with a roughing operation that ends quickly
    std::string AddMilledBox() {
        const auto body = AddBox(30, 20, 8);
        MachiningPlan plan;
        plan.mill = {StarterSetup(body)};
        plan.mill[0].operations.resize(1);
        Store(plan);
        return body;
    }
    /// Hands the next window that wants an answer to `use`. The progress windows before it close by themselves.
    void WhenAsked(const std::function<void(QDialog&)>& use) {
        auto* watch = new QTimer(&workspace);
        QObject::connect(watch, &QTimer::timeout, &workspace, [this, watch, use]() {
            QWidget* top = QApplication::activeModalWidget();
            auto* dialog = top ? qobject_cast<QDialog*>(top) : OpenPanel();
            if (dialog && !qobject_cast<QProgressDialog*>(dialog)) {
                watch->stop();
                watch->deleteLater();
                use(*dialog);
            }
        });
        watch->start(5);
    }
    void Simulate(const std::function<void(QDialog&)>& use) {
        bool isOpen = false;
        WhenAsked([&](QDialog& panel) {
            isOpen = panel.findChild<QSlider*>(QStringLiteral("camSlider")) != nullptr;
            if (isOpen) {
                use(panel);
            }
            panel.reject();
        });
        Click(QStringLiteral("camSimulateButton"));
        EXPECT_TRUE(isOpen) << status;
    }
    /// Answers the reminder, then the window for the file.
    void SaveInto(const QString& path) {
        WhenAsked([this, path](QDialog& asked) {
            EXPECT_EQ(asked.objectName(), QStringLiteral("camReminder"));
            WhenAsked([path](QDialog& dialog) {
                auto* files = qobject_cast<QFileDialog*>(&dialog);
                ASSERT_NE(files, nullptr);
                NameFile(*files, path);
                dialog.accept();
            });
            if (auto* reminder = qobject_cast<QMessageBox*>(&asked)) {
                reminder->button(QMessageBox::Save)->click();
            }
        });
        Click(QStringLiteral("saveProgramButton"));
    }

    QTemporaryDir settings;
    QTemporaryDir folder;
};

TEST_F(DesktopMachiningTest, TheTabComesWithTheFirstSetup) {
    const auto body = AddBox(30, 20, 8);
    const auto* ribbon = workspace.findChild<QTabWidget*>(QStringLiteral("InventorRibbon"));
    const int tab = MachiningController::Of(workspace)->Index();
    EXPECT_FALSE(ribbon->isTabVisible(tab));
    Click(QStringLiteral("openCamButton"));
    EXPECT_EQ(ribbon->currentIndex(), tab);
    EXPECT_FALSE(workspace.findChild<QLabel*>(QStringLiteral("camEmpty"))->isHidden());

    ClickAndAccept(QStringLiteral("millSetupButton"), {{"margin", 3}, {"side", 1}, {"zeroZ", 1}, {"zeroPoint", 1}});
    ASSERT_EQ(refusal, "");
    auto plan = Plan();
    ASSERT_EQ(plan.mill.size(), 1U) << status;
    EXPECT_EQ(plan.mill[0].bodyId, body) << "the only one";
    EXPECT_EQ(plan.mill[0].side, PartSide::Bottom);
    EXPECT_NEAR(plan.mill[0].margin, 3.0, 1e-9);
    EXPECT_FALSE(plan.mill[0].zeroOnTop);
    EXPECT_EQ(plan.mill[0].zeroPoint, 55);
    ASSERT_EQ(Tree().topLevelItemCount(), 1);
    EXPECT_EQ(Tree().topLevelItem(0)->childCount(), 5) << "machine, tools and three operations";
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_TRUE(Plan().IsEmpty()) << "one step";
}

TEST_F(DesktopMachiningTest, OperationsAreAddedAndSwitchedOff) {
    AddMilledBox();
    ClickAndAccept(QStringLiteral("rasterButton"), {{"tool", 1}, {"stepover", 0.4}, {"feed", 800}, {"angle", 30}});
    ASSERT_EQ(refusal, "");
    auto plan = Plan();
    ASSERT_EQ(plan.mill[0].operations.size(), 2U);
    EXPECT_EQ(plan.mill[0].operations[1].tool, 2);
    EXPECT_NEAR(plan.mill[0].operations[1].feed, 800.0, 1e-9);
    EXPECT_NEAR(plan.mill[0].operations[1].angle, 30.0, 1e-9);
    ClickAndAccept(QStringLiteral("rasterButton"), {{"tool", 1}, {"stepover", 5}});
    EXPECT_NE(refusal.find("stepover"), std::string::npos) << "wider than the tool";

    Tree().topLevelItem(0)->child(3)->setCheckState(0, Qt::Unchecked);
    QTest::qWait(50);
    EXPECT_FALSE(Plan().mill[0].operations[1].active);
    Tree().setCurrentItem(Tree().topLevelItem(0)->child(3));
    Click(QStringLiteral("camUp"));
    QTest::qWait(20);
    EXPECT_EQ(Plan().mill[0].operations[0].kind, OperationKind::Raster);
    Click(QStringLiteral("camDelete"));
    QTest::qWait(20);
    ASSERT_EQ(Plan().mill[0].operations.size(), 1U);
    EXPECT_EQ(Plan().mill[0].operations[0].kind, OperationKind::Roughing);
}

TEST_F(DesktopMachiningTest, MachineAndItsToolChanger) {
    AddMilledBox();
    ClickAndAccept(QStringLiteral("camMachineButton"), {{"controller", 1}, {"travelX", 500}, {"fastest", 4000}});
    ASSERT_EQ(refusal, "");
    const auto machine = Plan().mill[0].machine;
    EXPECT_EQ(machine.controller, Controller::LinuxCnc);
    EXPECT_TRUE(machine.changesTools) << "usual for it";
    EXPECT_NEAR(machine.travel.x, 500.0, 1e-9);
    EXPECT_NEAR(machine.fastest, 4000.0, 1e-9);
    // The next setup starts with this machine.
    ClickAndAccept(QStringLiteral("millSetupButton"));
    ASSERT_EQ(Plan().mill.size(), 2U);
    EXPECT_EQ(Plan().mill[1].machine.controller, Controller::LinuxCnc);
}

TEST_F(DesktopMachiningTest, PopularMachineFillsInTheRest) {
    AddMilledBox();
    const auto choose = [this](const QString& button, const QString& machine) {
        ClickAndUse(button, [&](QDialog& panel) {
            auto* known = panel.findChild<QComboBox*>(QStringLiteral("knownMachine"));
            EXPECT_EQ(known->findText(QStringLiteral("Sculpfun S9")), -1) << "no laser for milling";
            known->setCurrentText(machine);
            EXPECT_EQ(known->currentText(), machine);
            panel.accept();
        });
    };
    choose(QStringLiteral("camMachineButton"), QStringLiteral("Genmitsu 3018-PROVer"));
    auto setup = Plan().mill[0];
    EXPECT_EQ(setup.machine.name, "Genmitsu 3018-PROVer");
    EXPECT_EQ(setup.machine.controller, Controller::Grbl);
    EXPECT_NEAR(setup.machine.travel.y, 155.0, 1e-9);
    EXPECT_NEAR(setup.operations[0].spindle, 10000.0, 1e-9);
    EXPECT_NE(status.find("lowered"), std::string::npos) << status;

    choose(QStringLiteral("camMachineButton"), QStringLiteral("Makera Carvera"));
    setup = Plan().mill[0];
    EXPECT_EQ(setup.machine.controller, Controller::Other);
    EXPECT_TRUE(setup.machine.changesTools);
    EXPECT_NEAR(setup.machine.fastest, 6000.0, 1e-6);
    // The panel shows the machine again, and a value of its own stays.
    ClickAndUse(QStringLiteral("camMachineButton"), [](QDialog& panel) {
        EXPECT_EQ(panel.findChild<QComboBox*>(QStringLiteral("knownMachine"))->currentText(), QStringLiteral("Makera Carvera"));
        panel.findChild<QDoubleSpinBox*>(QStringLiteral("travelZ"))->setValue(100.0);
        panel.accept();
    });
    EXPECT_NEAR(Plan().mill[0].machine.travel.z, 100.0, 1e-9);
}

TEST_F(DesktopMachiningTest, GapBetweenThePartsFitsTheCutter) {
    Select(AddBox(40, 30, 3));
    ClickAndUse(QStringLiteral("cutSheetsButton"), [&](QDialog& panel) {
        auto* gap = panel.findChild<QDoubleSpinBox*>(QStringLiteral("gap"));
        auto* kind = panel.findChild<QComboBox*>(QStringLiteral("kind"));
        kind->setCurrentIndex(static_cast<int>(MachineKind::Laser));
        gap->setValue(2.0);
        kind->setCurrentIndex(static_cast<int>(MachineKind::Plasma));
        EXPECT_NEAR(gap->value(), 2.0, 1e-9) << "wide enough for a torch";
        kind->setCurrentIndex(static_cast<int>(MachineKind::Mill));
        EXPECT_NEAR(gap->value(), 7.0, 1e-9) << "for a cutter of 6 mm";
        Accept(panel, {});
    });
    ASSERT_EQ(refusal, "");
    auto plan = Plan();
    ASSERT_EQ(plan.flat.size(), 1U) << status;
    EXPECT_NEAR(plan.flat[0].sheet.gap, 7.0, 1e-9);

    ClickAndAccept(QStringLiteral("cuttingButton"), {{"diameter", 8}});
    ASSERT_EQ(refusal, "");
    EXPECT_NEAR(Plan().flat[0].sheet.gap, 9.0, 1e-9);
    EXPECT_NE(status.find("widened"), std::string::npos) << status;
    ClickAndAccept(QStringLiteral("cuttingButton"), {{"diameter", 3}});
    EXPECT_NEAR(Plan().flat[0].sheet.gap, 9.0, 1e-9) << "stays as it is";
}

TEST_F(DesktopMachiningTest, ToolTableIsCheckedAndRemembered) {
    AddMilledBox();
    ClickAndUse(QStringLiteral("toolTableButton"), [](QDialog& dialog) {
        auto* table = dialog.findChild<QTableWidget*>(QStringLiteral("toolTable"));
        ASSERT_EQ(table->rowCount(), 2);
        dialog.findChild<QPushButton*>(QStringLiteral("addTool"))->click();
        auto* number = qobject_cast<QSpinBox*>(table->cellWidget(2, 0));
        EXPECT_EQ(number->value(), 3) << "the next free one";
        number->setValue(1);
        auto* ok = dialog.findChild<QPushButton*>(QStringLiteral("rememberTools"));
        ok->click();
        EXPECT_TRUE(Text(dialog, "toolMessage").contains(QStringLiteral("number 1")));
        number->setValue(7);
        ok->click();
        dialog.accept();
    });
    EXPECT_EQ(Plan().mill[0].tools.size(), 3U);
    EXPECT_EQ(ToolTableDialog::Remembered().size(), 3U);
}

TEST_F(DesktopMachiningTest, SimulatesAndPutsTheModelBack) {
    AddMilledBox();
    auto* view = new ViewportWidget; // It never draws, so that this needs no graphics driver.
    workspace.AttachViewport(view);
    view->hide();
    view->renderWindow()->SetSize(800, 500);
    view->SyncDocument(session);
    view->FitAll();
    const auto before = view->CaptureCameraState();
    Simulate([&](QDialog& panel) {
        auto* slider = panel.findChild<QSlider*>(QStringLiteral("camSlider"));
        EXPECT_EQ(slider->value(), slider->maximum());
        EXPECT_FALSE(view->CaptureCameraState() == before);
        slider->setValue(slider->maximum() / 3);
        EXPECT_TRUE(Text(panel, "camWhere").contains(QStringLiteral("line"))) << Text(panel, "camWhere").toStdString();
        panel.findChild<QCheckBox*>(QStringLiteral("camPaths"))->setChecked(true);
        panel.findChild<QToolButton*>(QStringLiteral("camPlay"))->setChecked(true);
        const int at = slider->value();
        QTest::qWait(400);
        EXPECT_GT(slider->value(), at);
        EXPECT_TRUE(Text(panel, "camSummary").contains(QStringLiteral("nothing that would damage"))) << Text(panel, "camSummary").toStdString();
        EXPECT_TRUE(panel.findChild<QPushButton*>(QStringLiteral("camSave"))->isEnabled());
    });
    EXPECT_TRUE(view->CaptureCameraState() == before);
}

TEST_F(DesktopMachiningTest, FaultsAreListedAndNotSaved) {
    AddMilledBox();
    auto plan = Plan();
    plan.mill[0].machine.travel = {10.0, 10.0, 0.0};
    Store(plan);
    Simulate([&](QDialog& panel) {
        auto* issues = panel.findChild<QListWidget*>(QStringLiteral("camIssues"));
        ASSERT_GT(issues->count(), 0);
        issues->setCurrentRow(0);
        EXPECT_FALSE(panel.findChild<QPushButton*>(QStringLiteral("camSave"))->isEnabled());
    });
    Click(QStringLiteral("saveProgramButton")); // No window comes.
    EXPECT_TRUE(workspace.findChild<QMessageBox*>(QStringLiteral("camReminder")) == nullptr);
}

TEST_F(DesktopMachiningTest, SavesTheProgram) {
    AddMilledBox();
    const QString path = folder.filePath(QStringLiteral("part.nc"));
    SaveInto(path);
    QFile file(path);
    ASSERT_TRUE(file.open(QIODevice::ReadOnly)) << status;
    const auto program = Read(file.readAll().toStdString(), Plan().mill[0].machine);
    EXPECT_FALSE(program.IsBlocked());
    EXPECT_GT(program.motions.size(), 20U);
}

TEST_F(DesktopMachiningTest, CutsSheets) {
    const auto plate = AddBox(60, 40, 5);
    const auto other = AddBox(30, 30, 5, {100, 0, 0});
    Select(plate);
    ClickAndUse(QStringLiteral("cutSheetsButton"), [&](QDialog& panel) {
        auto* table = panel.findChild<QTableWidget*>(QStringLiteral("sheetItems"));
        ASSERT_EQ(table->rowCount(), 1);
        EXPECT_NEAR(panel.findChild<QDoubleSpinBox*>(QStringLiteral("thickness"))->value(), 5.0, 1e-6) << "that of the part";
        Accept(panel, {{"quantity1", 3}, {"kind", 1}, {"sheetWidth", 300}, {"sheetDepth", 200}});
    });
    ASSERT_EQ(refusal, "");
    auto plan = Plan();
    ASSERT_EQ(plan.flat.size(), 1U) << status;
    EXPECT_EQ(plan.flat[0].items[0].bodyId, plate);
    EXPECT_EQ(plan.flat[0].items[0].quantity, 3);
    EXPECT_EQ(plan.flat[0].machine.kind, MachineKind::Laser);
    ClickAndAccept(QStringLiteral("cuttingButton"), {{"kerf", 0.15}, {"power", 80}, {"passes", 2}});
    ASSERT_EQ(refusal, "");
    EXPECT_NEAR(Plan().flat[0].process.power, 800.0, 1e-9);

    plan = Plan();
    plan.flat[0].items.push_back({other, 2, true});
    Store(plan);
    Simulate([&](QDialog& panel) {
        EXPECT_TRUE(Text(panel, "camSummary").contains(QStringLiteral("Sheets: 1"))) << Text(panel, "camSummary").toStdString();
        EXPECT_NE(panel.findChild<QPushButton*>(QStringLiteral("camDxf")), nullptr);
    });
    const QString path = folder.filePath(QStringLiteral("sheet.nc"));
    SaveInto(path);
    EXPECT_TRUE(QFileInfo::exists(path)) << status;
}

TEST_F(DesktopMachiningTest, TwoOperationsAreSwitchedOffAtOnce) {
    MachiningPlan plan;
    plan.mill = {StarterSetup(AddBox(30, 20, 8))};
    Store(plan);
    auto* top = Tree().topLevelItem(0);
    ASSERT_EQ(top->childCount(), 5) << "machine, tools and three operations";
    // The first change fills the list again, so the row of the second one is gone when its turn comes.
    top->child(2)->setCheckState(0, Qt::Unchecked);
    top->child(3)->setCheckState(0, Qt::Unchecked);
    QTest::qWait(50);
    plan = Plan();
    ASSERT_EQ(plan.mill[0].operations.size(), 3U);
    EXPECT_FALSE(plan.mill[0].operations[0].active);
    EXPECT_FALSE(plan.mill[0].operations[1].active);
    EXPECT_TRUE(plan.mill[0].operations[2].active);
}

TEST_F(DesktopMachiningTest, WhatIsMissingIsSaid) {
    Click(QStringLiteral("openCamButton"));
    for (const char* name : {"millSetupButton", "cutSheetsButton", "roughingButton", "camSimulateButton", "saveProgramButton"}) {
        status.clear();
        Click(QString::fromLatin1(name));
        EXPECT_EQ(OpenDialog(), nullptr) << name;
    }
    AddMilledBox();
    auto plan = Plan();
    plan.mill[0].bodyId = "gone";
    Store(plan);
    Click(QStringLiteral("camSimulateButton"));
    EXPECT_EQ(OpenDialog(), nullptr) << "its body is gone";
}

} // namespace
