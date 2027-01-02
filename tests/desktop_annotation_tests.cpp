#include "desktop_test_fixture.hpp"

#include "drawing_canvas.hpp"
#include "spark3d/document/representations.hpp"
#include "spark3d/mbd/annotations.hpp"
#include "spark3d/mbd/stack_up.hpp"

#include <QCheckBox>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QPlainTextEdit>
#include <QSpinBox>
#include <QTemporaryDir>
#include <vtkGenericOpenGLRenderWindow.h>
#include <vtkRenderWindowInteractor.h>

namespace {

using namespace spark3d;
using mbd::SizeKind;
using mbd::SizeTolerance;

class DesktopAnnotationTest : public DesktopWorkspaceTest {
protected:
    DesktopAnnotationTest() { body = AddBox(60, 40, 20); }

    mbd::AnnotationSet Set() const { return mbd::Parse(session.Record(mbd::kAnnotationsRecord)).value; }
    std::vector<std::string> Texts() const {
        std::vector<std::string> out;
        const mbd::PartFeatures part(session);
        for (const auto& item : Set().items) {
            out.push_back(mbd::Describe(item, part));
        }
        return out;
    }
    void AddOn(const char* button, const std::string& face, const std::map<QString, QString>& texts = {}, const std::map<QString, double>& values = {}) {
        Select(face);
        refusal.clear();
        ClickAndUse(QString::fromLatin1(button), [&](QDialog& panel) {
            for (const auto& [name, text] : texts) {
                panel.findChild<QLineEdit*>(name)->setText(text);
            }
            Accept(panel, values);
        });
    }

    std::string body;
};

TEST_F(DesktopAnnotationTest, SizeBetweenTwoFacesFollowsTheModel) {
    Select(Face(body, {0, 0, 1}));
    ClickAndUse(QStringLiteral("modelSizeButton"), [&](QDialog& panel) {
        Accept(panel);
        EXPECT_NE(refusal.find("no size"), std::string::npos) << "One flat face has no size: " << refusal;
    });
    EXPECT_TRUE(Set().items.empty());
    Select(Face(body, {0, 0, 1}));
    refusal.clear();
    ClickAndUse(QStringLiteral("modelSizeButton"), [&](QDialog& panel) {
        Select(Face(body, {0, 0, -1}), true);
        EXPECT_EQ(panel.findChild<QComboBox*>(QStringLiteral("kind"))->count(), 1);
        Accept(panel, {{"tolerance", static_cast<double>(SizeTolerance::Symmetric)}, {"upper", 0.05}});
    });
    ASSERT_EQ(Set().items.size(), 1U) << refusal;
    EXPECT_EQ(Texts().front(), "20 ±0.05");
    ASSERT_NE(Row("Annotations (1)"), nullptr);
    ASSERT_NE(Row("Size: 20 ±0.05"), nullptr);

    ASSERT_TRUE(session.PushPullFace(body, Face(body, {0, 0, 1}), 5.0).ok);
    workspace.RefreshFromDocument();
    EXPECT_NE(Row("Size: 25 ±0.05"), nullptr);
    workspace.ExecuteRegistryCommand(QStringLiteral("edit.undo"));
    workspace.ExecuteRegistryCommand(QStringLiteral("edit.undo"));
    EXPECT_TRUE(Set().items.empty());
}

TEST_F(DesktopAnnotationTest, HoleCalloutSaysAllAndCountsEqualHoles) {
    for (const double x : {15.0, 45.0}) {
        document::FeatureNode hole;
        hole.type = document::FeatureType::Hole;
        hole.targetBodyId = body;
        hole.targetFaceId = Face(body, {0, 0, 1});
        hole.parameters = {{"offsetV", x - 30.0}, {"kind", 1.0}, {"diameter", 6.6}, {"throughAll", 1.0}, {"headDiameter", 11.0}, {"headDepth", 6.5}};
        ASSERT_TRUE(session.AddFeature(hole).ok);
    }
    workspace.RefreshFromDocument();
    Select(Face(body, {1, 0, 0}));
    ClickAndUse(QStringLiteral("holeCalloutButton"), [&](QDialog& panel) {
        Accept(panel);
        EXPECT_NE(refusal.find("wall of a hole"), std::string::npos) << refusal;
    });
    std::string wall;
    const mbd::PartFeatures part(session);
    for (const auto& face : part.Faces()) {
        if (part.Find(face)->shape == mbd::Feature::Shape::Cylinder && part.Find(face)->radius < 4.0) {
            wall = face.item;
        }
    }
    AddOn("holeCalloutButton", wall);
    ASSERT_EQ(Texts(), std::vector<std::string>{"2X Ø6.6 THRU ⌴Ø11 ↧6.5"}) << refusal;
    Select(wall);
    ClickAndUse(QStringLiteral("modelSizeButton"), [&](QDialog& panel) {
        EXPECT_FALSE(panel.findChild<QCheckBox*>(QStringLiteral("wholeHole"))->isHidden());
        EXPECT_FALSE(panel.findChild<QCheckBox*>(QStringLiteral("allEqual"))->isChecked());
        Accept(panel);
    });
    EXPECT_EQ(Texts().back(), "Ø6.6") << "A plain size says only the diameter";
    Select(wall);
    ClickAndUse(QStringLiteral("modelToleranceButton"), [&](QDialog& panel) {
        auto* all = panel.findChild<QCheckBox*>(QStringLiteral("allEqual"));
        ASSERT_NE(all, nullptr);
        EXPECT_FALSE(all->isHidden());
        EXPECT_TRUE(all->isChecked()) << "The callout is about both";
        panel.findChild<QLineEdit*>(QStringLiteral("value"))->setText(QStringLiteral("0.2"));
        Accept(panel, {{"characteristic", 9}});
    });
    ASSERT_EQ(Set().items.back().also.size(), 1U) << refusal;
    EXPECT_EQ(Texts().back().substr(0, 3), "2X ");
    AddOn("modelToleranceButton", Face(body, {0, 0, 1}), {{"value", "0.1"}}, {{"characteristic", 2}});
    EXPECT_TRUE(Set().items.back().also.empty());
}

TEST_F(DesktopAnnotationTest, SignsUseTheInputsOfTheDrawing) {
    AddOn("modelDatumButton", Face(body, {0, 0, -1}));
    AddOn("modelDatumButton", Face(body, {-1, 0, 0}));
    AddOn("modelToleranceButton", Face(body, {0, 0, 1}), {{"value", "0.1"}, {"datum1", "A"}}, {{"characteristic", 8}});
    AddOn("modelSurfaceButton", Face(body, {0, 0, 1}), {{"value", "Ra 1.6"}});
    AddOn("modelWeldButton", Face(body, {1, 0, 0}), {{"size", "5"}, {"size2", "8"}, {"angle2", "60°"}, {"tail", "135"}},
          {{"side", 3}, {"weld2", 2}, {"standard", 1}});
    EXPECT_EQ(Texts(), (std::vector<std::string>{"A", "B", "0.1 | A", "Ra 1.6", "5"}));
    const auto weld = std::get<drawing::Weld>(std::get<drawing::Sign>(Set().items.at(4).content));
    ASSERT_TRUE(weld.arrow && weld.other);
    EXPECT_EQ(weld.arrow->kind, drawing::WeldKind::Fillet);
    EXPECT_EQ(weld.other->kind, drawing::WeldKind::V);
    EXPECT_EQ(weld.other->angle, "60°");
    EXPECT_EQ(weld.standard, drawing::WeldStandard::Iso);
    EXPECT_NE(Row("Datum: B"), nullptr);
}

TEST_F(DesktopAnnotationTest, NoteNeedsATextAndAFace) {
    ClickAndUse(QStringLiteral("modelNoteButton"), [&](QDialog& panel) {
        auto* text = panel.findChild<QPlainTextEdit*>(QStringLiteral("text"));
        Accept(panel);
        EXPECT_TRUE(Set().items.empty());
        static_cast<void>(text);
    });
    Select(Face(body, {0, 0, 1}));
    ClickAndUse(QStringLiteral("modelNoteButton"), [&](QDialog& panel) {
        panel.findChild<QPlainTextEdit*>(QStringLiteral("text"))->setPlainText(QStringLiteral("Deburr"));
        Accept(panel);
    });
    EXPECT_EQ(Texts(), std::vector<std::string>{"Deburr"});
}

TEST_F(DesktopAnnotationTest, CheckListsWhatIsWrong) {
    AddOn("modelToleranceButton", Face(body, {0, 0, 1}), {{"value", "0.1"}, {"datum1", "C"}}, {{"characteristic", 8}});
    ClickAndUse(QStringLiteral("checkAnnotationsButton"), [&](QDialog& panel) {
        auto* list = panel.findChild<QListWidget*>(QStringLiteral("findings"));
        ASSERT_GT(list->count(), 0);
        EXPECT_TRUE(list->item(0)->text().startsWith(QStringLiteral("Error"))) << list->item(0)->text().toStdString();
        list->setCurrentRow(0);
        panel.reject();
    });
}

TEST_F(DesktopAnnotationTest, TheNextDatumIsOnlyAboutItsOwnFace) {
    workspace.AttachViewport(new viewport::ViewportWidget);
    AddOn("modelDatumButton", Face(body, {0, 0, -1}));
    ClickAndUse(QStringLiteral("modelDatumButton"), [&](QDialog& panel) {
        Select(Face(body, {-1, 0, 0}), true); // As a click in the view, which adds to what is selected
        Accept(panel, {});
    });
    ASSERT_EQ(Set().items.size(), 2U) << refusal;
    ASSERT_EQ(Set().items[1].on.size(), 1U);
    EXPECT_EQ(Set().items[1].on[0].item, Face(body, {-1, 0, 0}));
}

TEST_F(DesktopAnnotationTest, SettingsAndHiding) {
    AddOn("modelDatumButton", Face(body, {0, 0, -1}));
    ClickAndAccept(QStringLiteral("annotationSettingsButton"), {{"general", 2}, {"textHeight", 5.0}});
    EXPECT_EQ(Set().general, mbd::GeneralTolerance::Medium);
    EXPECT_DOUBLE_EQ(Set().textHeight, 5.0);
    Click(QStringLiteral("showAnnotationsButton"));
    EXPECT_FALSE(Set().shown);
    Click(QStringLiteral("showAnnotationsButton"));
    EXPECT_TRUE(Set().shown);
}

TEST_F(DesktopAnnotationTest, ViewsKeepTheirAnnotations) {
    workspace.AttachViewport(new viewport::ViewportWidget);
    AddOn("modelDatumButton", Face(body, {0, 0, -1}));
    AddOn("modelDatumButton", Face(body, {1, 0, 0}));
    ClickAndUse(QStringLiteral("newAnnotationViewButton"), [&](QDialog& panel) {
        panel.findChild<QLineEdit*>(QStringLiteral("name"))->setText(QStringLiteral("Front"));
        Accept(panel, {{"which", 2}});
    });
    auto views = document::ReadRepresentations(session);
    ASSERT_NE(views.ActiveView(), nullptr);
    EXPECT_EQ(views.ActiveView()->name, "Front");
    EXPECT_TRUE(views.ActiveView()->annotations && views.ActiveView()->annotations->empty());
    EXPECT_TRUE(views.ActiveView()->camera);

    AddOn("modelDatumButton", Face(body, {0, 1, 0}));
    EXPECT_EQ(document::ReadRepresentations(session).ActiveView()->annotations->size(), 1U) << "A new one belongs to the view that is shown";
    ClickAndUse(QStringLiteral("annotationsInViewButton"), [&](QDialog& panel) {
        auto* list = panel.findChild<QListWidget*>(QStringLiteral("annotations"));
        ASSERT_EQ(list->count(), 3);
        EXPECT_EQ(list->item(0)->checkState(), Qt::Unchecked);
        EXPECT_EQ(list->item(2)->checkState(), Qt::Checked);
        list->item(0)->setCheckState(Qt::Checked);
        Accept(panel, {});
    });
    EXPECT_EQ(document::ReadRepresentations(session).ActiveView()->annotations->size(), 2U);
}

TEST_F(DesktopAnnotationTest, WebPageHasWhatIsWritten) {
    AddOn("modelDatumButton", Face(body, {0, 0, -1}));
    Select(Face(body, {0, 0, 1}));
    ClickAndUse(QStringLiteral("modelNoteButton"), [&](QDialog& panel) {
        panel.findChild<QPlainTextEdit*>(QStringLiteral("text"))->setPlainText(QStringLiteral("</script>{{model}}"));
        Accept(panel, {});
    });
    ClickAndUse(QStringLiteral("annotationSettingsButton"), [&](QDialog& panel) {
        panel.findChild<QPlainTextEdit*>(QStringLiteral("generalNotes"))->setPlainText(QStringLiteral("Break sharp edges"));
        Accept(panel, {});
    });
    EXPECT_EQ(Set().notes, "Break sharp edges");
    const QTemporaryDir target;
    const QString path = target.filePath(QStringLiteral("part.html"));
    PickFile(path);
    Click(QStringLiteral("modelWebPageButton"));
    QFile file(path);
    ASSERT_TRUE(file.open(QIODevice::ReadOnly)) << refusal;
    const QByteArray page = file.readAll();
    if (const QString keep = qEnvironmentVariable("SPARK3D_KEEP_PAGE"); !keep.isEmpty()) { // To look at it in a browser
        QFile::copy(path, keep);
    }
    EXPECT_TRUE(page.contains("\"text\":\"Datum A\""));
    EXPECT_TRUE(page.contains("\\u003c/script>{{model}}")) << "Texts neither end the script nor get filled";
    EXPECT_TRUE(page.contains("Break sharp edges"));
    EXPECT_EQ(page.count("</script>"), 2);
    EXPECT_FALSE(page.contains("http://") || page.contains("https://")) << "It works without a connection";
    EXPECT_EQ(page.count("{{"), 1);
}

TEST_F(DesktopAnnotationTest, InspectionListNumbersAndSaves) {
    AddOn("modelToleranceButton", Face(body, {0, 0, 1}), {{"value", "0.1"}}, {{"characteristic", 1}});
    AddOn("modelDatumButton", Face(body, {0, 0, -1}));
    const QTemporaryDir target;
    for (const char* name : {"list.csv", "list.qif"}) {
        const QString path = target.filePath(QString::fromLatin1(name));
        ClickAndUse(QStringLiteral("inspectionListButton"), [&](QDialog& panel) {
            auto* list = panel.findChild<QListWidget*>(QStringLiteral("characteristics"));
            ASSERT_EQ(list->count(), 1) << "A datum is not measured";
            EXPECT_TRUE(list->item(0)->text().startsWith(QStringLiteral("1: Flatness"))) << list->item(0)->text().toStdString();
            list->setCurrentRow(0);
            PickFile(path);
            Accept(panel, {});
        });
        QFile file(path);
        ASSERT_TRUE(file.open(QIODevice::ReadOnly)) << refusal;
        EXPECT_TRUE(file.readAll().contains(path.endsWith(QStringLiteral("qif")) ? "<FlatnessCharacteristicDefinition" : "Flatness"));
    }
    EXPECT_EQ(Set().items[0].number, 1);
    EXPECT_EQ(Set().items[1].number, 0);
}

TEST_F(DesktopAnnotationTest, OpenFacesAreListed) {
    AddOn("modelDatumButton", Face(body, {0, 0, -1}));
    ClickAndUse(QStringLiteral("checkControlButton"), [&](QDialog& panel) {
        auto* list = panel.findChild<QListWidget*>(QStringLiteral("faces"));
        EXPECT_EQ(list->count(), 5);
        list->setCurrentRow(2);
        EXPECT_TRUE(panel.findChild<QLabel*>(QStringLiteral("facts"))->text().contains(QStringLiteral("given: 1")));
        panel.reject();
    });
}

TEST_F(DesktopAnnotationTest, ToleranceHasASecondRowAndGoesAllAround) {
    AddOn("modelToleranceButton", Face(body, {0, 0, 1}),
          {{"value", "0.5"}, {"datum1", "A"}, {"secondValue", "0.1"}, {"secondDatums", "A"}},
          {{"characteristic", 5}, {"reach", 1}, {"secondRow", 1}});
    ASSERT_EQ(Set().items.size(), 1U);
    const auto tolerance = std::get<drawing::GeometricTolerance>(std::get<drawing::Sign>(Set().items.front().content));
    EXPECT_EQ(tolerance.reach, drawing::ToleranceReach::AllAround);
    ASSERT_EQ(tolerance.more.size(), 1U);
    EXPECT_FALSE(tolerance.more.front().characteristic) << "Composite";
    EXPECT_EQ(tolerance.more.front().value, "0.1");
    EXPECT_EQ(tolerance.more.front().datums, std::vector<std::string>{"A"});
}

TEST_F(DesktopAnnotationTest, GeneralToleranceByDecimalsAndStandard) {
    AddOn("modelDatumButton", Face(body, {0, 0, -1}));
    EXPECT_EQ(Set().standard, drawing::DimensionStandard::Asme);
    ClickAndAccept(QStringLiteral("annotationSettingsButton"),
                   {{"standard", 1}, {"general", static_cast<double>(mbd::GeneralTolerance::ByDecimals)}, {"decimals1", 0.3}, {"angleTolerance", 2.0}});
    EXPECT_EQ(Set().standard, drawing::DimensionStandard::Iso);
    EXPECT_EQ(Set().general, mbd::GeneralTolerance::ByDecimals);
    EXPECT_DOUBLE_EQ(Set().byDecimals.lengths[1], 0.3);
    EXPECT_DOUBLE_EQ(Set().byDecimals.angle, 2.0);
}

TEST_F(DesktopAnnotationTest, WeldBetweenTwoFacesHasALengthAndGoesIntoATable) {
    const auto wall = AddBox(60, 8, 30, {0, 16, 20});
    Click(QStringLiteral("weldTableButton"));
    EXPECT_NE(Error().find("no welds"), std::string::npos) << Error();
    Select(Face(body, {0, 0, 1}));
    refusal.clear();
    ClickAndUse(QStringLiteral("modelWeldButton"), [&](QDialog& panel) {
        const auto* result = panel.findChild<QLabel*>(QStringLiteral("weldResult"));
        ASSERT_NE(result, nullptr);
        EXPECT_TRUE(result->text().contains(QStringLiteral("both faces"))) << result->text().toStdString();
        panel.findChild<QLineEdit*>(QStringLiteral("size"))->setText(QStringLiteral("6"));
        Select(Face(wall, {0, -1, 0}), true);
        EXPECT_TRUE(result->text().contains(QStringLiteral("60 mm"))) << result->text().toStdString();
        panel.findChild<QLineEdit*>(QStringLiteral("size"))->setText(QStringLiteral("big"));
        EXPECT_TRUE(result->text().contains(QStringLiteral("6x8"))) << result->text().toStdString();
        panel.findChild<QLineEdit*>(QStringLiteral("size"))->setText(QStringLiteral("6"));
        panel.findChild<QSpinBox*>(QStringLiteral("places"))->setValue(4);
        EXPECT_TRUE(result->text().contains(QStringLiteral("In all 4 places: 240 mm"))) << result->text().toStdString();
        Accept(panel);
    });
    ASSERT_EQ(Set().items.size(), 1U) << refusal;
    EXPECT_EQ(std::get<drawing::Weld>(std::get<drawing::Sign>(Set().items[0].content)).tail, "TYP 4 PLACES");
    EXPECT_EQ(Set().items[0].on.size(), 2U);
    EXPECT_EQ(session.ListBodies().size(), 2U) << "A weld is not a body";
    Click(QStringLiteral("weldTableButton"));
    auto& canvas = *workspace.findChild<ui::desktop::DrawingCanvas*>(QStringLiteral("drawingCanvas"));
    ASSERT_EQ(canvas.CurrentSheet().tables.size(), 1U);
    EXPECT_EQ(canvas.CurrentSheet().tables[0].kind, drawing::TableKind::Welds);
    Click(QStringLiteral("weldTableButton"));
    EXPECT_EQ(canvas.CurrentSheet().tables.size(), 1U) << "One table is enough";

    ClickAndUse(QStringLiteral("baseViewsButton"), [&](QDialog& panel) {
        auto* annotations = panel.findChild<QCheckBox*>(QStringLiteral("annotations"));
        ASSERT_NE(annotations, nullptr);
        EXPECT_FALSE(annotations->isHidden());
        annotations->setChecked(true);
        Accept(panel);
    });
    ASSERT_FALSE(canvas.CurrentSheet().views.empty());
    EXPECT_TRUE(canvas.CurrentSheet().views.back().annotations);
}

TEST_F(DesktopAnnotationTest, StackUpOfAnAngleIsInDegrees) {
    ClickAndAccept(QStringLiteral("annotationSettingsButton"), {{"general", 2}});
    Select(Face(body, {0, 0, 1}));
    ClickAndUse(QStringLiteral("stackUpButton"), [&](QDialog& panel) {
        const auto* note = panel.findChild<QLabel*>(QStringLiteral("stackResult"));
        auto* measure = panel.findChild<QComboBox*>(QStringLiteral("measure"));
        EXPECT_EQ(measure->currentIndex(), 0);
        Select(Face(body, {1, 0, 0}), true);
        EXPECT_EQ(measure->currentIndex(), 1) << "Faces that are not parallel have no distance";
        EXPECT_TRUE(note->text().contains(QStringLiteral("Nominal: 90.000\u00b0"))) << note->text().toStdString();
        EXPECT_TRUE(note->text().contains(QStringLiteral("89.500 to 90.500"))) << note->text().toStdString();
        panel.findChild<QLineEdit*>(QStringLiteral("highest"))->setText(QStringLiteral("90.2"));
        EXPECT_TRUE(note->text().contains(QStringLiteral("does not fit"))) << note->text().toStdString();
        Accept(panel);
    });
    auto stacks = mbd::ParseStackUps(session.Record(mbd::kStackUpsRecord)).value.items;
    ASSERT_EQ(stacks.size(), 1U) << Error();
    EXPECT_TRUE(stacks[0].isAngle);
    EXPECT_NEAR(stacks[0].highest.value_or(0.0), 90.2, 1e-9);

    // Parallel faces have a distance, and an angle when it is asked for.
    Select(Face(body, {0, 0, 1}));
    Select(Face(body, {0, 0, -1}), true);
    ClickAndUse(QStringLiteral("stackUpButton"), [&](QDialog& panel) {
        const auto* note = panel.findChild<QLabel*>(QStringLiteral("stackResult"));
        auto* measure = panel.findChild<QComboBox*>(QStringLiteral("measure"));
        EXPECT_EQ(measure->currentIndex(), 0);
        EXPECT_TRUE(note->text().contains(QStringLiteral("Nominal: 20.000 mm"))) << note->text().toStdString();
        measure->setCurrentIndex(1);
        EXPECT_TRUE(note->text().contains(QStringLiteral("Nominal: 0.000\u00b0"))) << note->text().toStdString();
        panel.findChild<QComboBox*>(QStringLiteral("stack"))->setCurrentIndex(1);
        EXPECT_EQ(measure->currentIndex(), 1);
        EXPECT_EQ(panel.findChild<QLineEdit*>(QStringLiteral("highest"))->text(), QStringLiteral("90.2"));
        panel.reject();
    });
}

TEST_F(DesktopAnnotationTest, StackUpIsSavedChangedAndDeleted) {
    const auto stacks = [&]() { return mbd::ParseStackUps(session.Record(mbd::kStackUpsRecord)).value.items; };
    const auto top = AddBox(60, 40, 30, {0, 0, 20});
    Select(Face(body, {0, 0, -1}));
    Select(Face(body, {0, 0, 1}), true);
    ClickAndAccept(QStringLiteral("modelSizeButton"), {{"tolerance", 1}, {"upper", 0.1}});
    ASSERT_EQ(Set().items.size(), 1U) << Error();
    ClickAndAccept(QStringLiteral("annotationSettingsButton"), {{"general", 2}});

    Select(Face(body, {0, 0, -1}));
    ClickAndUse(QStringLiteral("stackUpButton"), [&](QDialog& panel) {
        const auto* steps = panel.findChild<QListWidget*>(QStringLiteral("steps"));
        EXPECT_EQ(steps->count(), 0);
        Accept(panel);
        EXPECT_TRUE(stacks().empty()) << "One face is not enough";
    });
    Select(Face(body, {0, 0, -1}));
    ClickAndUse(QStringLiteral("stackUpButton"), [&](QDialog& panel) {
        const auto* note = panel.findChild<QLabel*>(QStringLiteral("stackResult"));
        auto* steps = panel.findChild<QListWidget*>(QStringLiteral("steps"));
        Select(Face(top, {0, 0, 1}), true);
        EXPECT_TRUE(note->text().contains(QStringLiteral("49.700 to 50.300"))) << note->text().toStdString(); // 20 ±0.1 and 30 ±0.2
        ASSERT_EQ(steps->count(), 3);
        panel.findChild<QLineEdit*>(QStringLiteral("highest"))->setText(QStringLiteral("50,2"));
        EXPECT_TRUE(note->text().contains(QStringLiteral("does not fit"))) << note->text().toStdString();
        steps->setCurrentRow(2);
        panel.findChild<QLineEdit*>(QStringLiteral("try"))->setText(QStringLiteral("0.05"));
        EXPECT_TRUE(note->text().contains(QStringLiteral("49.850 to 50.150 (fits)"))) << note->text().toStdString();
        EXPECT_EQ(steps->currentRow(), 2);
        panel.findChild<QLineEdit*>(QStringLiteral("lowest"))->setText(QStringLiteral("x"));
        Accept(panel);
    });
    EXPECT_TRUE(stacks().empty()) << "A limit has to be a number";
    Select(Face(body, {0, 0, -1}));
    Select(Face(top, {0, 0, 1}), true);
    ClickAndAccept(QStringLiteral("stackUpButton"));
    ASSERT_EQ(stacks().size(), 1U) << Error();
    EXPECT_EQ(stacks()[0].name, "Stack-up 1");

    ClickAndUse(QStringLiteral("stackUpButton"), [&](QDialog& panel) {
        panel.findChild<QComboBox*>(QStringLiteral("stack"))->setCurrentIndex(1);
        panel.findChild<QLineEdit*>(QStringLiteral("name"))->setText(QStringLiteral("Height"));
        Accept(panel);
    });
    ASSERT_EQ(stacks().size(), 1U);
    EXPECT_EQ(stacks()[0].name, "Height");
    ClickAndUse(QStringLiteral("stackUpButton"), [&](QDialog& panel) {
        EXPECT_FALSE(panel.findChild<QPushButton*>(QStringLiteral("deleteStackUp"))->isEnabled());
        panel.findChild<QComboBox*>(QStringLiteral("stack"))->setCurrentIndex(1);
        panel.findChild<QPushButton*>(QStringLiteral("deleteStackUp"))->click();
    });
    EXPECT_TRUE(stacks().empty());
    EXPECT_TRUE(session.Undo().ok);
    EXPECT_EQ(stacks().size(), 1U);
}

TEST_F(DesktopAnnotationTest, OnlyTheProgramMovesTheCameraOnTheDesktop) {
    auto* view = new viewport::ViewportWidget;
    auto* interactor = view->renderWindow()->GetInteractor();
    ASSERT_NE(interactor, nullptr);
    EXPECT_NE(interactor->GetInteractorStyle(), nullptr);
    workspace.AttachViewport(view);
    EXPECT_EQ(interactor->GetInteractorStyle(), nullptr) << "VTK would turn the view while an annotation is dragged";
}

TEST_F(DesktopAnnotationTest, DrawingViewsShowThem) {
    AddOn("modelDatumButton", Face(body, {0, 0, 1}));
    ClickAndAccept(QStringLiteral("baseViewsButton"), {{"orientation", 0}, {"scale", 6}});
    auto& canvas = *workspace.findChild<ui::desktop::DrawingCanvas*>(QStringLiteral("drawingCanvas"));
    const auto texts = [&]() {
        const auto& all = canvas.Graphics().labels;
        return std::count_if(all.begin(), all.end(), [](const auto& text) { return text.text == "A"; });
    };
    const auto before = texts();
    bool seen = false;
    QTimer::singleShot(0, [&]() {
        if (auto* panel = OpenDialog()) {
            seen = true;
            Accept(*panel, {{"annotations", 1}});
        }
    });
    emit canvas.EditRequested(canvas.CurrentSheet().views.front().id);
    EXPECT_TRUE(seen);
    EXPECT_EQ(texts(), before + 1);
}

TEST_F(DesktopAnnotationTest, StepFilesKeepTheAnnotations) {
    AddOn("modelDatumButton", Face(body, {0, 0, -1}));
    AddOn("modelToleranceButton", Face(body, {0, 0, 1}), {{"value", "0.1"}, {"datum1", "A"}}, {{"characteristic", 8}});
    const auto texts = Texts();
    ASSERT_EQ(texts.size(), 2U) << refusal;
    const auto file = Export(QStringLiteral("exportStepButton"), QStringLiteral("part.step"));
    EXPECT_TRUE(file.contains("PARALLELISM_TOLERANCE"));

    ImportHere(folder.filePath(QStringLiteral("part.step")));
    ASSERT_EQ(session.ListBodies().size(), 2U) << Error();
    EXPECT_EQ(Texts(), (std::vector<std::string>{"A", "0.1 | A", "B", "0.1 | B"}));
    workspace.ExecuteRegistryCommand(QStringLiteral("edit.undo"));
    EXPECT_EQ(session.ListBodies().size(), 1U) << "One step takes back the part and its annotations";
    EXPECT_EQ(Texts(), texts);

    ASSERT_TRUE(workspace.OpenFile(folder.filePath(QStringLiteral("part.step")))) << Error();
    EXPECT_EQ(Texts(), texts);
    EXPECT_FALSE(workspace.IsModified());
    EXPECT_FALSE(session.CanUndo());
}

} // namespace
