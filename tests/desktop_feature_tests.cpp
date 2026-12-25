// The panels of the modeling commands, and the feature history in the model browser.
#include "desktop_test_fixture.hpp"
#include "parameter_dialog.hpp"
#include "sketch_model_fixture.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/space_sketch.hpp"
#include "spark3d/kernel/space_curves.hpp"
#include "spark3d/viewport/camera_math.hpp"

#include <QDropEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QMimeData>
#include <QTableWidget>

#include <cmath>

#ifdef SPARK3D_HAS_SKETCH
#include "spark3d/sketch/sketch_editor.hpp"
#include "spark3d/sketch/space_solver.hpp"
#endif

namespace {

using spark3d::document::StandardPlane;
using spark3d::tests::Drawing;
namespace param = spark3d::document::param;

class DesktopFeatureTest : public DesktopWorkspaceTest {
protected:
    DesktopFeatureTest() {
        workspace.resize(1360, 800);
        workspace.show();
        QApplication::processEvents();
    }

    std::string Add(const FeatureNode& f) {
        const auto result = session.AddFeature(f);
        EXPECT_TRUE(result.ok) << result.error;
        workspace.RefreshFromDocument();
        return result.ok ? result.affectedFeatureIds.at(0) : std::string();
    }

    std::string AddSketch(const std::string& name, const Drawing& drawing, StandardPlane plane = StandardPlane::XY,
                          double offset = 0.0) {
        FeatureNode f;
        f.type = FeatureType::Sketch;
        f.name = name;
        f.sketch = std::make_shared<const spark3d::document::SketchData>(drawing.Data());
        f.parameters = {{param::kPlane, static_cast<double>(plane)}, {param::kOffset, offset}};
        return Add(f);
    }

    /// Double-clicks a feature in the browser and hands the panel to `use`, which has to close it.
    void Edit(const std::string& name, const std::function<void(QDialog&)>& use) {
        auto* row = Row(name);
        ASSERT_NE(row, nullptr) << name;
        bool sawPanel = false;
        QTimer::singleShot(0, [&]() {
            if (auto* panel = OpenDialog()) {
                sawPanel = true;
                use(*panel);
            }
        });
        emit workspace.findChild<QTreeWidget*>(QStringLiteral("modelBrowser"))->itemDoubleClicked(row, 0);
        QApplication::processEvents();
        EXPECT_TRUE(sawPanel) << status;
        EXPECT_TRUE(session.EditedFeatureId().empty());
    }

    static void Pick(QDialog& panel, const char* field) {
        auto* button = panel.findChild<QToolButton*>(QString::fromLatin1(field));
        ASSERT_NE(button, nullptr) << field;
        button->click();
    }

    static void Type(QDialog& panel, const char* field, const QString& text) {
        auto* box = panel.findChild<QDoubleSpinBox*>(QString::fromLatin1(field));
        ASSERT_NE(box, nullptr) << field;
        box->selectAll();
        QTest::keyClicks(box, text);
    }

    static void CheckInList(QDialog& panel, const char* list, const std::string& name) {
        auto* items = panel.findChild<QListWidget*>(QString::fromLatin1(list));
        ASSERT_NE(items, nullptr) << list;
        const auto found = items->findItems(QString::fromStdString(name), Qt::MatchExactly);
        ASSERT_EQ(found.size(), 1) << name;
        found.front()->setCheckState(Qt::Checked);
    }

    /// Drops a row of the browser onto the upper half of another one.
    void Drag(const std::string& what, const std::string& onto) {
        auto* browser = workspace.findChild<QTreeWidget*>(QStringLiteral("modelBrowser"));
        QApplication::processEvents();
        browser->setCurrentItem(Row(what));
        const QRect place = browser->visualItemRect(Row(onto));
        QMimeData data;
        data.setData(QStringLiteral("application/x-qabstractitemmodeldatalist"), {});
        QDropEvent drop(QPointF(place.center().x(), place.top() + 2), Qt::MoveAction, &data, Qt::LeftButton, Qt::NoModifier);
        // Qt drops nothing that was not dragged from the tree itself, so hand it over directly.
        EXPECT_TRUE(static_cast<QObject&>(workspace).eventFilter(browser->viewport(), &drop));
        QApplication::processEvents();
    }

    std::vector<std::string> Names() const {
        std::vector<std::string> names;
        for (const auto& f : session.ListFeatures()) {
            names.push_back(f.name);
        }
        return names;
    }

    /// The flat rim of a shell with 2 mm walls that is open at z = 20.
    std::string Rim(const std::string& body) const {
        for (const auto& f : session.ListFaces(body)) {
            if (f.info.normal.z > 0.999 && std::abs(f.info.centroid.z - 20.0) < 1.0e-6) {
                return f.id;
            }
        }
        return {};
    }

    std::string EdgeWhere(const std::string& body, const std::function<bool(const spark3d::kernel::EdgeInfo&)>& test) {
        for (const auto& e : session.ListEdges(body)) {
            if (test(e.info)) {
                return e.id;
            }
        }
        ADD_FAILURE() << "no such edge";
        return {};
    }
};

/// A part from another program, which is one finished shape.
class FindFeaturesTest : public DesktopFeatureTest {
protected:
    std::string Import() {
        spark3d::kernel::HoleSpec hole;
        hole.axis = {{20, 20, 10}, {0, 0, -1}};
        hole.diameter = 8.0;
        hole.throughAll = true;
        const auto plate = KernelAdapter::MakeHole(KernelAdapter::MakeBox(60, 40, 10).value, hole);
        FeatureNode f;
        f.type = FeatureType::ImportedBody;
        f.name = "Plate";
        f.importedBrep = std::make_shared<const std::string>(KernelAdapter::SerializeBrep(plate.value).value);
        Add(f);
        return LastBody();
    }

    /// Waits for the panel with the result, and hands it to `use`.
    void WhenFound(const std::function<void(QDialog&)>& use, int tries = 1000) {
        QTimer::singleShot(10, &workspace, [this, use, tries]() {
            for (auto* panel : workspace.findChildren<QDialog*>(QStringLiteral("commandPanel"))) {
                if (panel->isVisibleTo(&workspace)) {
                    sawPanel = true;
                    use(*panel);
                    return;
                }
            }
            if (tries > 0) {
                WhenFound(use, tries - 1);
            }
        });
    }

    bool sawPanel = false;
};

TEST_F(FindFeaturesTest, ReplacesAnImportInOneUndoStep) {
    if (!workspace.findChild<QToolButton*>(QStringLiteral("findFeaturesButton"))) {
        FAIL() << "no button";
    }
    const auto body = Import();
    const double volume = Volume(body);
    WhenFound([](QDialog& panel) {
        const auto found = panel.findChild<QLabel*>(QStringLiteral("foundFeatures"))->text();
        EXPECT_TRUE(found.contains(QStringLiteral("Extrusions: 1"))) << found.toStdString();
        EXPECT_TRUE(found.contains(QStringLiteral("Holes: 1"))) << found.toStdString();
        const auto comparison = panel.findChild<QLabel*>(QStringLiteral("comparison"))->text();
        EXPECT_TRUE(comparison.contains(QStringLiteral("matches the original"))) << comparison.toStdString();
        panel.accept();
    });
    Click(QStringLiteral("findFeaturesButton"));
    ASSERT_TRUE(sawPanel) << Error();
    EXPECT_EQ(session.ListFeatures().size(), 4U) << Error(); // Two sketches, an extrusion and a hole
    EXPECT_NEAR(Volume(body), volume, 1.0e-3);
    EXPECT_NE(Row("Hole 1"), nullptr);

    ASSERT_TRUE(session.Undo().ok);
    ASSERT_EQ(session.ListFeatures().size(), 1U);
    EXPECT_EQ(session.ListFeatures().front().name, "Plate");
}

TEST_F(FindFeaturesTest, CancelChangesNothing) {
    Import();
    const auto content = session.ContentId();
    WhenFound([](QDialog& panel) { panel.reject(); });
    Click(QStringLiteral("findFeaturesButton"));
    ASSERT_TRUE(sawPanel) << Error();
    EXPECT_EQ(session.ContentId(), content);

    // The same while it is still searching.
    QTimer::singleShot(0, &workspace, [this]() {
        auto* progress = workspace.findChild<QProgressDialog*>(QStringLiteral("findFeaturesProgress"));
        ASSERT_NE(progress, nullptr);
        emit progress->canceled(); // The Cancel button
    });
    Click(QStringLiteral("findFeaturesButton"));
    EXPECT_EQ(session.ContentId(), content);
    EXPECT_EQ(status, "Cancelled. Nothing was changed.");
}

TEST_F(FindFeaturesTest, RefusesABodyThatWasMadeHere) {
    AddBox(10, 10, 10);
    Click(QStringLiteral("findFeaturesButton"));
    EXPECT_NE(Error().find("already has its features"), std::string::npos) << Error();
    EXPECT_EQ(session.ListFeatures().size(), 1U);
}

TEST_F(DesktopFeatureTest, WorkFeaturesStartFromWhatIsSelected) {
    const auto body = AddBox(40, 40, 20);
    const auto place = [&]() { return session.ListFeatures().back().plane; };

    Select(EdgeAt(body, {20, 0, 20}));
    ClickAndAccept(QStringLiteral("workPlaneButton"), {{"angle", 45}});
    ASSERT_EQ(session.ListFeatures().back().type, FeatureType::WorkPlane) << status;
    EXPECT_EQ(session.ListFeatures().back().parameters.at(param::kKind), 1.0);
    EXPECT_NEAR(std::abs(place().normal.y), std::sqrt(0.5), 1.0e-9);
    EXPECT_NEAR(place().origin.z, 20.0, 1.0e-9);

    Select(EdgeAt(body, {0, 0, 10}));
    ClickAndAccept(QStringLiteral("workAxisButton"), {});
    EXPECT_EQ(session.ListFeatures().back().parameters.at(param::kKind), 1.0);
    EXPECT_NEAR(std::abs(place().normal.z), 1.0, 1.0e-9);

    Select(EdgeAt(body, {20, 0, 20}));
    Select(EdgeAt(body, {0, 20, 20}), true);
    ClickAndAccept(QStringLiteral("workPointButton"), {});
    EXPECT_EQ(session.ListFeatures().back().parameters.at(param::kKind), 2.0);
    EXPECT_NEAR(place().origin.z, 20.0, 1.0e-9);
    EXPECT_NEAR(place().origin.x, 0.0, 1.0e-9);

    // Each has its row in the browser and can be changed there.
    const auto name = session.ListFeatures()[1].name;
    Edit(name, [&](QDialog& panel) {
        EXPECT_FALSE(panel.findChild<QDoubleSpinBox*>(QStringLiteral("offset"))->isVisible());
        panel.findChild<QComboBox*>(QStringLiteral("kind"))->setCurrentIndex(0);
        EXPECT_TRUE(panel.findChild<QDoubleSpinBox*>(QStringLiteral("offset"))->isVisible());
        Type(panel, "offset", QStringLiteral("5"));
        panel.accept();
    });
    const auto changed = session.ListFeatures()[1];
    EXPECT_TRUE(changed.targetEdgeIds.empty());
    EXPECT_FALSE(changed.parameters.contains(param::kAngleDeg));
    EXPECT_NEAR(changed.plane.origin.z, 5.0, 1.0e-9);
}

TEST_F(DesktopFeatureTest, AnExtrusionIsEditedInOneUndoStep) {
    AddSketch("Base", Drawing().Rect({0, 0}, {20, 10}));
    ClickAndAccept(QStringLiteral("extrudeButton"), {{"distance", 5}});
    ExpectAdded(FeatureType::ExtrudeSketch, 2);
    const auto body = LastBody();
    EXPECT_NEAR(Volume(body), 1000.0, 1.0e-6);

    Edit("Extrusion1", [&](QDialog& panel) {
        EXPECT_TRUE(session.ListBodies().empty()); // As the feature found the model
        EXPECT_DOUBLE_EQ(panel.findChild<QDoubleSpinBox*>(QStringLiteral("distance"))->value(), 5.0);
        Accept(panel, {{"distance", 8}, {"side", 3}, {"distance2", 2}});
    });
    EXPECT_NEAR(Volume(body), 2000.0, 1.0e-6) << status;
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_NEAR(Volume(body), 1000.0, 1.0e-6);

    const auto content = session.ContentId();
    Edit("Extrusion1", [&](QDialog& panel) {
        panel.findChild<QDoubleSpinBox*>(QStringLiteral("distance"))->setValue(50.0);
        panel.reject();
    });
    EXPECT_EQ(session.ContentId(), content);
    EXPECT_NEAR(Volume(body), 1000.0, 1.0e-6);
}

TEST_F(DesktopFeatureTest, AFieldTakesFormulasAndFollowsTheirParameters) {
    ASSERT_TRUE(session.SetGlobalParameter("width", "12").ok);
    AddSketch("Base", Drawing().Rect({0, 0}, {10, 10}));
    ClickAndUse(QStringLiteral("extrudeButton"), [&](QDialog& panel) {
        Type(panel, "distance", QStringLiteral("width / 2"));
        Accept(panel);
    });
    ExpectAdded(FeatureType::ExtrudeSketch, 2);
    EXPECT_NEAR(Volume(LastBody()), 600.0, 1.0e-6);
    ASSERT_TRUE(session.SetGlobalParameter("width", "40").ok);
    EXPECT_NEAR(Volume(LastBody()), 2000.0, 1.0e-6);

    workspace.RefreshFromDocument();
    Edit("Extrusion1", [&](QDialog& panel) {
        const auto* box = panel.findChild<QDoubleSpinBox*>(QStringLiteral("distance"));
        EXPECT_EQ(box->text(), QStringLiteral("width / 2 = 20 mm"));
        Type(panel, "distance", QStringLiteral("3"));
        Accept(panel);
    });
    EXPECT_NEAR(Volume(LastBody()), 300.0, 1.0e-6);
    EXPECT_TRUE(session.ListFeatures().back().formulas.empty());
}

TEST_F(DesktopFeatureTest, MeasuresOneItemOrTheDistanceBetweenTwo) {
    const auto first = AddBox(40, 30, 20);
    const auto second = AddBox(10, 10, 10, {60, 0, 0});
    auto* view = new spark3d::viewport::ViewportWidget;
    workspace.AttachViewport(view);
    view->SyncDocument(session);
    ClickAndUse(QStringLiteral("measureButton"), [&](QDialog& panel) {
        const auto* note = panel.findChild<QLabel*>(QStringLiteral("measurement"));
        ASSERT_NE(note, nullptr);
        EXPECT_TRUE(note->text().contains(QString::fromStdString(NameOf(second)))) << "all bodies at first";
        Select(Face(first, {1, 0, 0}), true);
        EXPECT_TRUE(note->text().contains(QStringLiteral("600 mm²"))) << note->text().toStdString();
        Select(Face(second, {-1, 0, 0}), true);
        EXPECT_TRUE(note->text().contains(QStringLiteral("Distance: 20 mm"))) << note->text().toStdString();
        Select(Face(first, up), true);
        EXPECT_EQ(view->SelectedItems().size(), 2u);
        EXPECT_TRUE(note->text().contains(QStringLiteral("Angle: 90°"))) << note->text().toStdString();
        panel.accept();
    });
}

class DesktopSectionTest : public DesktopFeatureTest {
protected:
    DesktopSectionTest() {
        box = AddBox(40, 30, 20);
        view = new spark3d::viewport::ViewportWidget;
        workspace.AttachViewport(view);
        view->SyncDocument(session);
    }

    void Key(int key) {
        QTest::keyClick(view, static_cast<Qt::Key>(key));
        QApplication::processEvents();
    }

    void PickFace(Vec3 normal) {
        Select(Face(box, normal));
        QApplication::processEvents();
    }

    void Run(const char* command) {
        DesktopFeatureTest::Run(command);
        QApplication::processEvents();
    }

    [[nodiscard]] QDoubleSpinBox* Amount() { return workspace.findChild<QDoubleSpinBox*>(QStringLiteral("sectionAmount")); }
    [[nodiscard]] bool ToolsShown() { return workspace.findChild<QWidget*>(QStringLiteral("sectionToolbar"))->isVisible(); }

    std::string box;
    spark3d::viewport::ViewportWidget* view = nullptr;
};

TEST_F(DesktopSectionTest, HalfSectionFollowsTheFaceAndTheTypedDistance) {
    const auto content = session.ContentId();
    Click(QStringLiteral("sectionButton"));
    EXPECT_TRUE(ToolsShown());
    EXPECT_FALSE(view->CurrentSectionView()) << "nothing is cut before a plane is picked";
    PickFace(up);
    ASSERT_TRUE(view->CurrentSectionView());
    EXPECT_NEAR(view->CurrentSectionView()->first.origin.z, 20.0, 0.01);
    Amount()->setValue(-12.0);
    EXPECT_NEAR(view->CurrentSectionView()->first.origin.z, 8.0, 1e-9);
    EXPECT_NEAR(view->CurrentSectionView()->first.normal.z, 1.0, 1e-9);

    Click(QStringLiteral("sectionFlip"));
    EXPECT_NEAR(view->CurrentSectionView()->first.origin.z, 8.0, 1e-9);
    EXPECT_NEAR(view->CurrentSectionView()->first.normal.z, -1.0, 1e-9);
    EXPECT_NEAR(Amount()->value(), 12.0, 1e-9);

    emit view->SectionDragged(spark3d::viewport::SectionGrip::Move, 2.0, false);
    emit view->SectionDragged(spark3d::viewport::SectionGrip::Move, 3.0, true);
    EXPECT_NEAR(view->CurrentSectionView()->first.origin.z, 5.0, 1e-9);
    Key(Qt::Key_Return);
    EXPECT_FALSE(ToolsShown());
    EXPECT_TRUE(view->CurrentSectionView());
    Run("tools.end_section");
    EXPECT_FALSE(view->CurrentSectionView());
    EXPECT_EQ(session.ContentId(), content);
}

TEST_F(DesktopSectionTest, ASelectedFaceIsTakenAtOnceAndCancelRestoresWhatWasThere) {
    PickFace(up);
    Run("tools.section");
    ASSERT_TRUE(view->CurrentSectionView());
    Key(Qt::Key_Return);
    const double z = view->CurrentSectionView()->first.origin.z;
    Run("tools.section");
    EXPECT_FALSE(view->CurrentSectionView());
    PickFace({1, 0, 0});
    Amount()->setValue(-5.0);
    EXPECT_NEAR(view->CurrentSectionView()->first.origin.x, 35.0, 1e-9);
    Key(Qt::Key_Escape);
    ASSERT_TRUE(view->CurrentSectionView());
    EXPECT_NEAR(view->CurrentSectionView()->first.origin.z, z, 1e-9);
    EXPECT_FALSE(ToolsShown());
}

TEST_F(DesktopSectionTest, QuarterSectionTakesTwoPlanes) {
    using Kind = spark3d::viewport::SectionView::Kind;
    Run("tools.quarter_section");
    PickFace({1, 0, 0});
    Amount()->setValue(-20.0);
    ASSERT_TRUE(view->CurrentSectionView());
    EXPECT_FALSE(view->CurrentSectionView()->HasTwoPlanes());
    Key(Qt::Key_Return);
    EXPECT_TRUE(ToolsShown()) << "the second plane is missing";
    PickFace({0, -1, 0});
    Amount()->setValue(-15.0);
    ASSERT_TRUE(view->CurrentSectionView()->HasTwoPlanes());
    EXPECT_EQ(view->CurrentSectionView()->kind, Kind::Quarter);
    EXPECT_NEAR(view->CurrentSectionView()->first.origin.x, 20.0, 1e-9);
    EXPECT_NEAR(view->CurrentSectionView()->second->origin.y, 15.0, 1e-9);
    Key(Qt::Key_Return);
    EXPECT_FALSE(ToolsShown());
    EXPECT_TRUE(view->CurrentSectionView()->HasTwoPlanes());
}

TEST_F(DesktopSectionTest, TheSectionTurnsAroundTheMiddleOfTheModel) {
    PickFace(up);
    Run("tools.section");
    Amount()->setValue(-10.0);
    Click(QStringLiteral("sectionTurn"));
    EXPECT_NEAR(Amount()->value(), 0.0, 1e-9) << "an angle now";
    Amount()->setValue(90.0);
    const auto& plane = view->CurrentSectionView()->first;
    EXPECT_NEAR(plane.normal.z, 0.0, 1e-9);
    EXPECT_NEAR(plane.origin.x, 20.0, 1e-6);
    EXPECT_NEAR(plane.origin.y, 15.0, 1e-6);
    EXPECT_NEAR(plane.origin.z, 10.0, 1e-6);
    Click(QStringLiteral("sectionCancel"));
    EXPECT_FALSE(view->CurrentSectionView());
}

TEST_F(DesktopSectionTest, ANewDocumentIsShownWhole) {
    PickFace(up);
    Run("tools.section");
    Key(Qt::Key_Return);
    workspace.findChild<QAction*>(QStringLiteral("showSketches"))->trigger();
    EXPECT_FALSE(view->CurrentObjectVisibility().sketches);
    Run("file.new");
    EXPECT_FALSE(view->CurrentSectionView());
    EXPECT_TRUE(view->CurrentObjectVisibility().sketches);
}

TEST_F(DesktopSectionTest, EachOpenDocumentKeepsItsSectionAndVisibility) {
    PickFace(up);
    Run("tools.section");
    Amount()->setValue(-12.0);
    workspace.findChild<QAction*>(QStringLiteral("showSketches"))->trigger();
    Run("file.new"); // Ends the command and keeps the section.
    EXPECT_FALSE(ToolsShown());
    EXPECT_FALSE(view->CurrentSectionView());
    EXPECT_TRUE(view->CurrentObjectVisibility().sketches);
    workspace.findChild<QToolButton*>(QStringLiteral("otherDocumentTab"))->click();
    QApplication::processEvents();
    ASSERT_TRUE(view->CurrentSectionView());
    EXPECT_NEAR(view->CurrentSectionView()->first.origin.z, 8.0, 1e-9);
    EXPECT_FALSE(view->CurrentObjectVisibility().sketches);
    EXPECT_FALSE(workspace.findChild<QAction*>(QStringLiteral("showSketches"))->isChecked());
}

TEST_F(DesktopSectionTest, DistancesAreInTheUnitOfTheDocument) {
    ASSERT_TRUE(spark3d::document::SetUnit(session, spark3d::document::LengthUnit::Inch).ok);
    PickFace(up);
    Run("tools.section");
    auto* line = Amount()->findChild<QLineEdit*>();
    line->selectAll();
    QTest::keyClicks(line, QStringLiteral("-0.5"));
    QTest::keyClick(Amount(), Qt::Key_Return);
    QApplication::processEvents();
    ASSERT_TRUE(view->CurrentSectionView());
    EXPECT_NEAR(view->CurrentSectionView()->first.origin.z, 20.0 - 12.7, 1e-6);
    EXPECT_EQ(Amount()->text(), QStringLiteral("-0.5 in"));
    Click(QStringLiteral("sectionTurn"));
    EXPECT_EQ(Amount()->text(), QStringLiteral("0°"));
}

TEST_F(DesktopSectionTest, TheLookOfTheViewIsRemembered) {
    using spark3d::viewport::DisplayMode;
    const auto trigger = [this](const char* name) { workspace.findChild<QAction*>(QString::fromLatin1(name))->trigger(); };
    trigger("watercolorButton");
    EXPECT_EQ(view->CurrentDisplayMode(), DisplayMode::Watercolor);
    EXPECT_FALSE(workspace.findChild<QAction*>(QStringLiteral("shadedEdgesButton"))->isChecked());
    Click(QStringLiteral("groundPlaneButton"));
    trigger("objectShadowsButton");
    EXPECT_TRUE(view->CurrentGroundAndShadows().ground);
    EXPECT_TRUE(view->CurrentGroundAndShadows().objectShadows);
    EXPECT_FALSE(view->CurrentGroundAndShadows().groundShadow);

    DocumentSession other;
    DesktopWorkspace next(other);
    auto* second = new spark3d::viewport::ViewportWidget;
    next.AttachViewport(second);
    EXPECT_EQ(second->CurrentDisplayMode(), DisplayMode::Watercolor);
    EXPECT_TRUE(second->CurrentGroundAndShadows().ground);
    EXPECT_TRUE(second->CurrentGroundAndShadows().objectShadows);

    trigger("shadedEdgesButton");
    Click(QStringLiteral("groundPlaneButton"));
    trigger("allShadowsButton");
    EXPECT_TRUE(view->CurrentGroundAndShadows().ambientShadows);
    trigger("allShadowsButton");
    EXPECT_EQ(view->CurrentGroundAndShadows(), spark3d::viewport::GroundAndShadows{});
}

TEST_F(DesktopFeatureTest, NumberFieldsHaveRoomForTheirText) {
    const auto box = AddBox(40, 40, 20);
    Select(Face(box, up));
    ClickAndUse(QStringLiteral("holeButton"), [](QDialog& panel) {
        QApplication::processEvents();
        int checked = 0;
        for (const auto* field : panel.findChildren<QDoubleSpinBox*>()) {
            if (!field->isVisible()) {
                continue;
            }
            ++checked;
            const auto* line = field->findChild<QLineEdit*>();
            const auto name = field->objectName().toStdString();
            EXPECT_GT(line->width(), line->fontMetrics().horizontalAdvance(line->text())) << name;
            EXPECT_GE(line->x(), 4) << name;
            EXPECT_LE(line->geometry().right(), field->width() - 4) << name;
        }
        EXPECT_GE(checked, 5);
        panel.reject();
    });
}

TEST_F(DesktopFeatureTest, TheFirstClickIntoANumberSelectsAllOfIt) {
    const auto box = AddBox(80, 80, 20);
    Select(Face(box, up));
    ClickAndUse(QStringLiteral("holeButton"), [](QDialog& panel) {
        QApplication::processEvents();
        std::vector<QDoubleSpinBox*> fields;
        for (auto* field : panel.findChildren<QDoubleSpinBox*>()) {
            if (field->isVisible() && field->isEnabled()) {
                fields.push_back(field);
            }
        }
        ASSERT_GE(fields.size(), 2U);
        const auto click = [](QDoubleSpinBox* field) {
            auto* line = field->findChild<QLineEdit*>();
            QTest::mouseClick(line, Qt::LeftButton, {}, {20, line->height() / 2});
        };
        const auto number = [](QDoubleSpinBox* field) { return field->cleanText().toStdString(); };
        for (auto* field : {fields[0], fields[1], fields[0]}) {
            field->setValue(12.0);
            click(field);
            QTest::keyClicks(field, QStringLiteral("7"));
            EXPECT_EQ(number(field), "7") << "typing replaces the value after one click";
        }
        // A second click sets the cursor.
        click(fields[1]);
        EXPECT_TRUE(fields[1]->findChild<QLineEdit*>()->hasSelectedText());
        QTest::qWait(QApplication::doubleClickInterval() + 50);
        click(fields[1]);
        EXPECT_FALSE(fields[1]->findChild<QLineEdit*>()->hasSelectedText());
        // Neither does a click into what is being typed select anything.
        QTest::keyClicks(fields[1], QStringLiteral("3"));
        QTest::qWait(QApplication::doubleClickInterval() + 50);
        click(fields[1]);
        EXPECT_FALSE(fields[1]->findChild<QLineEdit*>()->hasSelectedText());
        // Three clicks select all of it, however long the third one takes to arrive.
        auto* line = fields[1]->findChild<QLineEdit*>();
        QTest::mouseDClick(line, Qt::LeftButton, {}, {20, line->height() / 2});
        QTest::qWait(QApplication::doubleClickInterval() + 50);
        click(fields[1]);
        QTest::keyClicks(fields[1], QStringLiteral("9"));
        EXPECT_EQ(number(fields[1]), "9");
        panel.reject();
    });
}

TEST_F(DesktopFeatureTest, AMessageLeavesTheFieldsWhereTheyAre) {
    const auto box = AddBox(80, 80, 20);
    Select(Face(box, up));
    ClickAndUse(QStringLiteral("holeButton"), [](QDialog& panel) {
        QApplication::processEvents();
        const auto places = [&]() {
            std::map<std::string, int> out;
            for (const auto* field : panel.findChildren<QAbstractSpinBox*>()) {
                if (field->isVisible()) {
                    out[field->objectName().toStdString()] = field->mapTo(panel.window(), QPoint()).y();
                }
            }
            return out;
        };
        const auto before = places();
        ASSERT_GE(before.size(), 2U);
        const auto* message = panel.findChild<QLabel*>(QStringLiteral("panelMessage"));
        auto* wrong = panel.findChild<QDoubleSpinBox*>(QStringLiteral("offsetU"));
        ASSERT_NE(wrong, nullptr);
        wrong->setFocus();
        wrong->selectAll();
        QTest::keyClicks(wrong, QStringLiteral("abc"));
        QTest::keyClick(wrong, Qt::Key_Return);
        EXPECT_FALSE(message->isHidden());
        QTest::qWait(50);
        EXPECT_EQ(places(), before);
        panel.reject();
    });
}

TEST_F(DesktopFeatureTest, APanelStaysOpenAndSaysWhatIsWrong) {
    const auto box = AddBox(40, 40, 20);
    Select(Face(box, up));
    ClickAndUse(QStringLiteral("holeButton"), [&](QDialog& panel) {
        panel.findChild<QDoubleSpinBox*>(QStringLiteral("offsetU"))->setValue(500.0);
        panel.accept();
        EXPECT_NE(panel.result(), QDialog::Accepted);
        EXPECT_NE(panel.findChild<QLabel*>(QStringLiteral("panelMessage"))->text().indexOf("does not touch"), -1);
        panel.findChild<QDoubleSpinBox*>(QStringLiteral("offsetU"))->setValue(5.0);
        panel.accept();
        EXPECT_EQ(panel.result(), QDialog::Accepted);
    });
    ExpectAdded(FeatureType::Hole, 2);
}

TEST_F(DesktopFeatureTest, AWrongNumberIsRefusedAndStaysInItsField) {
    AddSketch("Base", Drawing().Rect({0, 0}, {30, 20}));
    ClickAndUse(QStringLiteral("extrudeButton"), [&](QDialog& panel) {
        auto* distance = panel.findChild<QDoubleSpinBox*>(QStringLiteral("distance"));
        ASSERT_NE(distance, nullptr);
        const auto* text = distance->findChild<QLineEdit*>();
        const auto* message = panel.findChild<QLabel*>(QStringLiteral("panelMessage"));
        const auto enter = [&](const QString& typed) {
            distance->setFocus();
            distance->selectAll();
            QTest::keyClick(distance, Qt::Key_Delete);
            QTest::keyClicks(distance, typed);
            QTest::keyClick(distance, Qt::Key_Return);
        };
        for (const auto* wrong : {"0", "abc", "", "-10"}) {
            enter(QString::fromLatin1(wrong));
            panel.accept();
            EXPECT_NE(panel.result(), QDialog::Accepted) << wrong;
            EXPECT_FALSE(message->text().isEmpty()) << wrong;
            EXPECT_FALSE(message->isHidden()) << wrong;
            EXPECT_TRUE(text->text().startsWith(QString::fromLatin1(wrong))) << text->text().toStdString();
        }
        EXPECT_TRUE(message->text().startsWith(QStringLiteral("Distance A: "))) << message->text().toStdString();
        distance->selectAll();
        QTest::keyClicks(distance, QStringLiteral("12"));
        EXPECT_TRUE(message->text().isEmpty()) << message->text().toStdString();
        panel.accept();
        EXPECT_EQ(panel.result(), QDialog::Accepted);
    });
    EXPECT_NEAR(Volume(LastBody()), 30.0 * 20.0 * 12.0, 1.0e-3);
}

TEST_F(DesktopFeatureTest, ExtrusionsEndAtAPickedFace) {
    AddBox(40, 40, 10, {0, 0, 30});
    AddSketch("Base", Drawing().Rect({5, 5}, {15, 15}));
    ClickAndUse(QStringLiteral("extrudeButton"), [&](QDialog& panel) {
        panel.findChild<QComboBox*>(QStringLiteral("extent"))->setCurrentIndex(3);
        EXPECT_FALSE(panel.findChild<QPushButton*>(QStringLiteral("okButton"))->isEnabled());
        Select(Face("body_1", {0, 0, -1}));
        Accept(panel);
    });
    ExpectAdded(FeatureType::ExtrudeSketch, 3);
    EXPECT_NEAR(Volume(LastBody()), 100.0 * 30.0, 1.0e-3);
}

TEST_F(DesktopFeatureTest, SketchesBecomeSweepsLoftsAndCoils) {
    // The path starts at the origin and goes straight up.
    AddSketch("Path", Drawing().Chain({{0, 0}, {0, 30}}, false), StandardPlane::XZ);
    AddSketch("Profile", Drawing().Circle({0, 0}, 2.0));
    ClickAndAccept(QStringLiteral("sweepButton"));
    ExpectAdded(FeatureType::SweepSketch, 3);
    EXPECT_NEAR(Volume(LastBody()), kPi * 4.0 * 30.0, 1.0e-3) << "the panel should tell path and profile apart";

    AddSketch("Bottom", Drawing().Rect({100, 0}, {110, 10}));
    AddSketch("Top", Drawing().Rect({100, 0}, {110, 10}), StandardPlane::XY, 20.0);
    ClickAndUse(QStringLiteral("loftButton"), [&](QDialog& panel) {
        const auto* sections = panel.findChild<QListWidget*>(QStringLiteral("sections"));
        int checked = 0;
        for (int i = 0; i < sections->count(); ++i) {
            checked += sections->item(i)->checkState() == Qt::Checked ? 1 : 0;
        }
        EXPECT_EQ(checked, 2); // The sketches that nothing uses yet
        Accept(panel, {{"ruled", 1}, {"operation", 0}});
    });
    ExpectAdded(FeatureType::LoftSketch, 6);
    EXPECT_NEAR(Volume(LastBody()), 2000.0, 1.0e-3);

    AddSketch("Wire", Drawing().Circle({20, 0}, 1.0), StandardPlane::XZ);
    ClickAndAccept(QStringLiteral("coilButton"), {{"pitch", 5}, {"turns", 3}, {"operation", 0}});
    ExpectAdded(FeatureType::Coil, 8);
    // The cross-section sweeps along the way around the axis (Pappus).
    EXPECT_NEAR(Volume(LastBody()), kPi * 2.0 * kPi * 20.0 * 3.0, 6.0);
}

TEST_F(DesktopFeatureTest, ExtrusionsMakeWallsAndStartElsewhere) {
    AddSketch("Base", Drawing().Rect({0, 0}, {20, 10}));
    ClickAndAccept(QStringLiteral("extrudeButton"), {{"distance", 10}, {"thinWall", 1}, {"thickness", 2}, {"wallSide", 1}, {"start", 1}, {"startOffset", 5}});
    ExpectAdded(FeatureType::ExtrudeSketch, 2);
    const auto wall = LastBody();
    EXPECT_NEAR(Volume(wall), (200.0 - 96.0) * 10.0, 1.0e-3);
    EXPECT_NEAR(session.GetBodyBoundingBox(wall).value.min.z, 5.0, 1.0e-6);
    const auto made = session.ListFeatures().back();
    Edit(made.name, [&](QDialog& panel) {
        EXPECT_TRUE(panel.findChild<QCheckBox*>(QStringLiteral("thinWall"))->isChecked());
        EXPECT_TRUE(panel.findChild<QDoubleSpinBox*>(QStringLiteral("taper"))->isHidden());
        Accept(panel, {{"thinWall", 0}, {"start", 0}});
    });
    EXPECT_NEAR(Volume(wall), 2000.0, 1.0e-3);
    const auto plain = session.GetFeature(made.id)->parameters;
    for (const char* name : {param::kThickness, param::kWallSide, param::kStart, param::kOffset}) {
        EXPECT_FALSE(plain.contains(name)) << name;
    }

    // An open line makes a surface, until the user wants a wall.
    AddSketch("Line", Drawing().Chain({{50, 0}, {80, 0}}, false));
    ClickAndUse(QStringLiteral("extrudeButton"), [&](QDialog& panel) {
        auto* sketch = panel.findChild<QComboBox*>(QStringLiteral("sketch"));
        sketch->setCurrentIndex(sketch->findText(QStringLiteral("Line")));
        auto* result = panel.findChild<QComboBox*>(QStringLiteral("operation"));
        EXPECT_EQ(result->currentIndex(), result->count() - 1);
        panel.findChild<QCheckBox*>(QStringLiteral("thinWall"))->setChecked(true);
        EXPECT_EQ(result->currentIndex(), 0);
        panel.findChild<QComboBox*>(QStringLiteral("start"))->setCurrentIndex(2);
        EXPECT_FALSE(panel.findChild<QPushButton*>(QStringLiteral("okButton"))->isEnabled());
        Select(Face(wall, up));
        Accept(panel, {{"distance", 4}, {"thickness", 3}});
    });
    ExpectAdded(FeatureType::ExtrudeSketch, 4);
    EXPECT_NEAR(Volume(LastBody()), 30.0 * 3.0 * 4.0, 1.0e-3);
    EXPECT_NEAR(session.GetBodyBoundingBox(LastBody()).value.min.z, 10.0, 1.0e-6);
    Edit(session.ListFeatures().back().name, [&](QDialog& panel) {
        EXPECT_NE(panel.findChild<QToolButton*>(QStringLiteral("startFace"))->text(), QString());
        Accept(panel, {{"distance", 8}});
    });
    EXPECT_NEAR(Volume(LastBody()), 30.0 * 3.0 * 8.0, 1.0e-3) << status;
}

TEST_F(DesktopFeatureTest, SweepsTwistAndFollowARail) {
    AddSketch("Path", Drawing().Chain({{0, 0}, {0, 30}}, false), StandardPlane::XZ);
    AddSketch("Rail", Drawing().Chain({{5, 0}, {10, 30}}, false), StandardPlane::XZ);
    AddSketch("Profile", Drawing().Rect({-5, -5}, {5, 5}));
    const auto choose = [](QDialog& panel, const char* list, const char* name) {
        auto* choice = panel.findChild<QComboBox*>(QString::fromLatin1(list));
        ASSERT_GE(choice->findText(QString::fromLatin1(name)), 0) << list;
        choice->setCurrentIndex(choice->findText(QString::fromLatin1(name)));
    };
    ClickAndUse(QStringLiteral("sweepButton"), [&](QDialog& panel) {
        choose(panel, "path", "Path");
        Accept(panel, {{"twist", 45}});
    });
    ExpectAdded(FeatureType::SweepSketch, 4);
    const auto made = session.ListFeatures().back();
    EXPECT_NEAR(session.GetBodyBoundingBox(LastBody()).value.max.x, std::sqrt(50.0), 0.01);
    Edit(made.name, [&](QDialog& panel) {
        choose(panel, "rail", "Rail");
        EXPECT_TRUE(panel.findChild<QDoubleSpinBox*>(QStringLiteral("twist"))->isHidden());
        Accept(panel, {{"scaleToRail", 1}});
    });
    EXPECT_NEAR(Volume(LastBody()), 7000.0, 5.0) << status;
    EXPECT_EQ(session.GetFeature(made.id)->referenceFeatureIds.size(), 2u);
    EXPECT_FALSE(session.GetFeature(made.id)->parameters.contains(param::kTwistDeg));
    Edit(made.name, [&](QDialog& panel) {
        EXPECT_EQ(panel.findChild<QComboBox*>(QStringLiteral("path"))->currentText(), QStringLiteral("Path"));
        EXPECT_EQ(panel.findChild<QComboBox*>(QStringLiteral("rail"))->currentText(), QStringLiteral("Rail"));
        Accept(panel, {{"rail", 0}});
    });
    EXPECT_NEAR(Volume(LastBody()), 3000.0, 1.0e-3) << status;
}

TEST_F(DesktopFeatureTest, ASweepTakesATable) {
    AddSketch("Path", Drawing().Chain({{0, 0}, {0, 50}}, false), StandardPlane::XZ);
    AddSketch("Profile", Drawing().Rect({-4, -4}, {4, 4}));
    const auto row = [](QDialog& panel, int i) { panel.findChild<QListWidget*>(QStringLiteral("lawRows"))->setCurrentRow(i); };
    const auto number = [](QDialog& panel, const char* name) { return panel.findChild<QDoubleSpinBox*>(QString::fromLatin1(name)); };
    ClickAndUse(QStringLiteral("sweepButton"), [&](QDialog& panel) {
        auto* path = panel.findChild<QComboBox*>(QStringLiteral("path"));
        path->setCurrentIndex(path->findText(QStringLiteral("Path")));
        EXPECT_TRUE(panel.findChild<QListWidget*>(QStringLiteral("lawRows"))->isHidden());
        panel.findChild<QComboBox*>(QStringLiteral("sizeAndTwist"))->setCurrentIndex(1);
        EXPECT_FALSE(panel.findChild<QListWidget*>(QStringLiteral("lawRows"))->isHidden());
        EXPECT_TRUE(number(panel, "twist")->isHidden());
        EXPECT_FALSE(panel.findChild<QPushButton*>(QStringLiteral("removeRow"))->isEnabled()) << "two rows are the least";
        row(panel, 0);
        panel.findChild<QPushButton*>(QStringLiteral("addRow"))->click();
        EXPECT_NEAR(number(panel, "rowAt")->value(), 50.0, 1.0e-9);
        number(panel, "rowSize")->setValue(50);
        number(panel, "rowTwist")->setValue(45);
        row(panel, 2);
        EXPECT_NEAR(number(panel, "rowSize")->value(), 100.0, 1.0e-9);
        Accept(panel, {{"rowTwist", 90}});
    });
    ExpectAdded(FeatureType::SweepSketch, 3);
    const auto sweep = session.ListFeatures().back();
    EXPECT_EQ(sweep.law, (std::vector<spark3d::kernel::LawPoint>{{0.0, 1.0, 0.0}, {0.5, 0.5, 45.0}, {1.0, 1.0, 90.0}}));
    EXPECT_LT(Volume(LastBody()), 0.8 * 64 * 50);

    Edit(sweep.name, [&](QDialog& panel) {
        row(panel, 1);
        EXPECT_NEAR(number(panel, "rowTwist")->value(), 45.0, 1.0e-9);
        panel.findChild<QPushButton*>(QStringLiteral("removeRow"))->click();
        Accept(panel, {{"rowTwist", 0}});
    });
    EXPECT_NEAR(Volume(LastBody()), 64 * 50, 0.5) << status;
}

TEST_F(DesktopFeatureTest, ALoftJoinsPointsThatBelongTogether) {
    AddSketch("Bottom", Drawing().Rect({-10, -10}, {10, 10}));
    AddSketch("Top", Drawing().Rect({-10, -10}, {10, 10}), StandardPlane::XY, 30.0);
    const auto button = [](QDialog& panel, const char* name) { return panel.findChild<QPushButton*>(QString::fromLatin1(name)); };
    ClickAndUse(QStringLiteral("loftButton"), [&](QDialog& panel) {
        panel.findChild<QComboBox*>(QStringLiteral("ruled"))->setCurrentIndex(1);
        auto* sets = panel.findChild<QListWidget*>(QStringLiteral("matchSets"));
        EXPECT_TRUE(sets->isHidden());
        button(panel, "addSet")->click();
        button(panel, "addSet")->click();
        EXPECT_FALSE(sets->isHidden());
        EXPECT_EQ(sets->count(), 2);
        button(panel, "removeSet")->click();
        EXPECT_EQ(sets->count(), 1);
        auto* section = panel.findChild<QComboBox*>(QStringLiteral("matchSection"));
        EXPECT_EQ(section->count(), 2);
        section->setCurrentIndex(1);
        auto* place = panel.findChild<QDoubleSpinBox*>(QStringLiteral("matchPlace"));
        EXPECT_NEAR(place->value(), 0.0, 1.0e-9) << "the corner above the first one";
        Accept(panel, {{"matchPlace", 1}});
    });
    ExpectAdded(FeatureType::LoftSketch, 3);
    const auto loft = session.ListFeatures().back();
    EXPECT_EQ(loft.matchedPlaces, (std::vector<spark3d::kernel::MatchedPlaces>{{0.0, 1.0}}));
    EXPECT_NEAR(Volume(LastBody()), 8000, 0.5);
    Edit(loft.name, [&](QDialog& panel) {
        EXPECT_EQ(panel.findChild<QListWidget*>(QStringLiteral("matchSets"))->count(), 1);
        button(panel, "removeSet")->click();
        Accept(panel, {});
    });
    EXPECT_TRUE(session.ListFeatures().back().matchedPlaces.empty());
    EXPECT_NEAR(Volume(LastBody()), 12000, 0.5) << status;
}

TEST_F(DesktopFeatureTest, LoftsFollowRailsAndEndStraight) {
    AddSketch("Bottom", Drawing().Rect({-10, -10}, {10, 10}));
    AddSketch("Top", Drawing().Rect({-10, -10}, {10, 10}), StandardPlane::XY, 30.0);
    AddSketch("Rail", Drawing().Chain({{10, 0}, {14, 15}, {10, 30}}, false), StandardPlane::XZ);
    ClickAndUse(QStringLiteral("loftButton"), [&](QDialog& panel) {
        CheckInList(panel, "rails", "Rail");
        const auto* sections = panel.findChild<QListWidget*>(QStringLiteral("sections"));
        const auto rail = sections->findItems(QStringLiteral("Rail"), Qt::MatchExactly);
        ASSERT_EQ(rail.size(), 1);
        EXPECT_FALSE(rail.front()->flags().testFlag(Qt::ItemIsEnabled));
        Accept(panel);
    });
    ExpectAdded(FeatureType::LoftSketch, 4);
    const auto made = session.ListFeatures().back();
    EXPECT_EQ(made.referenceFeatureIds.size(), 3u);
    const auto bulged = session.GetBodyBoundingBox(LastBody()).value;
    EXPECT_NEAR(bulged.max.x - bulged.min.x, 24.0, 0.15);
    Edit(made.name, [&](QDialog& panel) {
        const auto* rails = panel.findChild<QListWidget*>(QStringLiteral("rails"));
        ASSERT_EQ(rails->count(), 1);
        EXPECT_EQ(rails->item(0)->checkState(), Qt::Checked);
        rails->item(0)->setCheckState(Qt::Unchecked);
        Accept(panel, {{"startCondition", 1}, {"startWeight", 2}});
    });
    const auto now = *session.GetFeature(made.id);
    EXPECT_EQ(now.referenceFeatureIds.size(), 2u);
    EXPECT_EQ(now.parameters.at(param::kStartWeight), 2.0);
    EXPECT_FALSE(now.parameters.contains(param::kEndWeight));
    EXPECT_NEAR(Volume(LastBody()), 12000.0, 1.0) << "straight sides stay straight";
}

TEST_F(DesktopFeatureTest, FilletsAndDraftsShowTheirOptions) {
    const auto box = AddBox(40, 40, 20);
    Select(EdgeWhere(box, [](const auto& e) { return e.start.z > 19.0 && e.end.z > 19.0 && e.start.y < 1.0 && e.end.y < 1.0; }));
    ClickAndAccept(QStringLiteral("filletButton"), {{"size", 1}, {"radius", 3.0 * std::sqrt(2.0)}});
    ExpectAdded(FeatureType::Fillet, 2);
    EXPECT_NEAR(Volume(box), 32000.0 - (1.0 - kPi / 4.0) * 9.0 * 40.0, 0.05);
    Edit("Fillet1", [&](QDialog& panel) {
        EXPECT_TRUE(panel.findChild<QCheckBox*>(QStringLiteral("variable"))->isHidden());
        Accept(panel, {{"size", 0}, {"variable", 1}, {"between", 1}, {"radius", 2}, {"radius2", 2}, {"middleRadius", 4}});
    });
    const auto fillet = session.ListFeatures().back();
    EXPECT_FALSE(fillet.parameters.contains(param::kChord));
    EXPECT_EQ(fillet.parameters.at(param::kMiddleRadius), 4.0);
    EXPECT_LT(Volume(box), 32000.0 - (1.0 - kPi / 4.0) * 4.0 * 40.0 - 20.0);
    session.Undo();
    session.Undo();
    workspace.RefreshFromDocument();

    Select(Face(box, {1, 0, 0}));
    Select(Face(box, {-1, 0, 0}), true);
    ClickAndAccept(QStringLiteral("draftButton"), {{"kind", 2}, {"offset", 10}, {"angle", 5}});
    ExpectAdded(FeatureType::Draft, 2);
    EXPECT_NEAR(Volume(box), 32000.0 - 4.0 * 0.5 * 10.0 * 10.0 * std::tan(5.0 * kPi / 180.0) * 40.0, 1.0e-2);
    const auto draft = session.ListFeatures().back();
    Edit(draft.name, [&](QDialog& panel) {
        EXPECT_TRUE(panel.findChild<QComboBox*>(QStringLiteral("axis"))->isHidden());
        Accept(panel, {{"kind", 0}});
    });
    EXPECT_NEAR(Volume(box), 32000.0 - 2.0 * 0.5 * 20.0 * 20.0 * std::tan(5.0 * kPi / 180.0) * 40.0, 1.0e-2) << status;
    EXPECT_FALSE(session.GetFeature(draft.id)->parameters.contains(param::kOffset));
}

TEST_F(DesktopFeatureTest, AlignPutsABodyOnAnother) {
    const auto still = AddBox(20, 20, 10);
    const auto moving = AddBox(10, 10, 5, {100, 50, 30});
    Select(Face(moving, {0, 0, -1}));
    ClickAndUse(QStringLiteral("alignButton"), [&](QDialog& panel) {
        Select(Face(still, up));
        Accept(panel, {{"offset", 2}});
    });
    ExpectAdded(FeatureType::AlignBody, 3);
    const auto box = session.GetBodyBoundingBox(moving).value;
    EXPECT_NEAR(box.min.z, 12.0, 1.0e-6);
    EXPECT_NEAR(0.5 * (box.min.x + box.max.x), 10.0, 1.0e-6);
}

TEST_F(DesktopFeatureTest, PlasticPartsFollowTheirRule) {
    ClickAndUse(QStringLiteral("plasticRuleButton"), [&](QDialog& panel) {
        panel.findChild<QComboBox*>(QStringLiteral("plastic"))->setCurrentText(QStringLiteral("Polycarbonate (PC)"));
        Accept(panel, {{"wall", 2}, {"draft", 0}, {"radius", 0}});
    });
    EXPECT_EQ(session.GetGlobalParameterValue("PlasticWall"), 2.0) << status;
    EXPECT_NEAR(session.GetGlobalParameterValue("PlasticWallMost").value_or(0.0), 3.81, 1.0e-9);

    // Two shells that meet at z = 20.
    const auto lower = AddBox(60, 40, 20);
    Select(Face(lower, up));
    ClickAndAccept(QStringLiteral("shellButton"));
    ExpectAdded(FeatureType::Shell, 2);
    EXPECT_EQ(session.ListFeatures().back().formulas.at(param::kThickness), "-(PlasticWall)");
    const auto upper = AddBox(60, 40, 20, {0, 0, 20});
    Select(Face(upper, {0, 0, -1}));
    ClickAndAccept(QStringLiteral("shellButton"));
    ExpectAdded(FeatureType::Shell, 4);
    const double shell = 60 * 40 * 20 - 56 * 36 * 18;
    ASSERT_NEAR(Volume(lower), shell, 1.0e-6);
    ASSERT_NEAR(Volume(upper), shell, 1.0e-6);

    AddSketch("Screws", Drawing().Mark({15, 20}).Mark({45, 20}), StandardPlane::XY, 20.0);
    Select(upper);
    ClickAndUse(QStringLiteral("bossButton"), [&](QDialog& panel) {
        EXPECT_TRUE(panel.findChild<QComboBox*>(QStringLiteral("kind"))->isHidden()) << "both bodies are filled in";
        panel.findChild<QComboBox*>(QStringLiteral("screw"))->setCurrentIndex(3);
        EXPECT_NEAR(panel.findChild<QDoubleSpinBox*>(QStringLiteral("threadHole"))->value(), 3 * 0.85, 1.0e-6);
        Accept(panel);
    });
    ExpectAdded(FeatureType::Boss, 6);
    EXPECT_EQ(session.ListFeatures().back().toolBodyId, lower);
    EXPECT_NEAR(Volume(lower), shell + 2 * kPi / 4 * (36 * 18 - 2.55 * 2.55 * 7.5), 1.0e-2);
    EXPECT_GT(Volume(upper), shell + 100);

    const double before = Volume(lower);
    Select(Rim(lower));
    ClickAndAccept(QStringLiteral("lipButton"));
    ExpectAdded(FeatureType::Lip, 7);
    EXPECT_GT(Volume(lower), before + 150);
    EXPECT_EQ(session.ListFeatures().back().formulas.at(param::kWidth), "PlasticWall * 0.5");

    AddSketch("Hooks", Drawing().Mark({30, 38}), StandardPlane::XY, 20.0);
    Select(lower);
    ClickAndAccept(QStringLiteral("snapFitButton"), {{"depth", 0.8}});
    ExpectAdded(FeatureType::SnapFit, 9);
    EXPECT_NEAR(session.GetBodyBoundingBox(lower).value.max.z, 20 + 6 + 0.5 + 0.8 / std::tan(kPi / 6), 0.01);

    // The whole part follows the rule.
    const auto thin = Volume(upper);
    ASSERT_TRUE(session.SetGlobalParameter("PlasticWall", "2.5").ok);
    EXPECT_GT(Volume(upper), thin + 500);
}

TEST_F(DesktopFeatureTest, AnUnfinished3DSketchIsNotDroppedWithoutAQuestion) {
    AddBox(40, 40, 20);
    ClickAndUse(QStringLiteral("sketch3dButton"), [&](QDialog& panel) {
        for (const double z : {0.0, 40.0}) {
            panel.findChild<QDoubleSpinBox*>(QStringLiteral("nextZ"))->setValue(z);
            panel.findChild<QPushButton*>(QStringLiteral("addPoint"))->click();
        }
        Answer(QMessageBox::Cancel);
        Click(QStringLiteral("filletButton"));
        EXPECT_EQ(OpenDialog(), &panel) << "the sketch stays open";
        panel.accept();
        EXPECT_EQ(panel.result(), QDialog::Accepted);
    });
    ExpectAdded(FeatureType::Sketch3D, 2);
}

#ifdef SPARK3D_HAS_SKETCH
TEST_F(DesktopFeatureTest, A3DSketchIsTypedConstrainedAndSwept) {
    session.SetSketchSolver(spark3d::sketch::SolveConstraints, [](spark3d::document::SpaceSketch& s) { return spark3d::sketch::SolveSpaceConstraints(s); });
    const auto press = [](QDialog& panel, const char* name) { panel.findChild<QPushButton*>(QString::fromLatin1(name))->click(); };
    ClickAndUse(QStringLiteral("sketch3dButton"), [&](QDialog& panel) {
        auto* list = panel.findChild<QListWidget*>(QStringLiteral("items"));
        const auto add = [&](double x, double y, double z) {
            panel.findChild<QDoubleSpinBox*>(QStringLiteral("nextX"))->setValue(x);
            panel.findChild<QDoubleSpinBox*>(QStringLiteral("nextY"))->setValue(y);
            panel.findChild<QDoubleSpinBox*>(QStringLiteral("nextZ"))->setValue(z);
            press(panel, "addPoint");
        };
        panel.accept();
        EXPECT_NE(panel.result(), QDialog::Accepted) << "there is no line yet";
        add(0, 0, 0);
        add(0, 0, 40);
        add(30, 0, 0);
        add(0, 25, 5);
        press(panel, "undoStep");
        add(0, 25, 0);
        EXPECT_TRUE(list->isHidden());

        // Rounds both corners and makes the last line longer.
        panel.findChild<QComboBox*>(QStringLiteral("tool"))->setCurrentIndex(0);
        ASSERT_EQ(list->count(), 7) << "four points and three lines";
        const auto choose = [&](int row) {
            list->clearSelection();
            list->item(row)->setSelected(true);
        };
        for (const int corner : {1, 2}) {
            choose(corner);
            EXPECT_FALSE(panel.findChild<QDoubleSpinBox*>(QStringLiteral("bend"))->isHidden());
            panel.findChild<QDoubleSpinBox*>(QStringLiteral("bend"))->setValue(5.0);
        }
        choose(0);
        EXPECT_TRUE(panel.findChild<QDoubleSpinBox*>(QStringLiteral("bend"))->isHidden()) << "an end is no corner";
        panel.findChild<QCheckBox*>(QStringLiteral("fixed"))->setChecked(true);
        choose(6);
        panel.findChild<QComboBox*>(QStringLiteral("rule"))->setCurrentIndex(1);
        press(panel, "addRule");
        panel.findChild<QComboBox*>(QStringLiteral("rule"))->setCurrentIndex(6);
        press(panel, "addRule");
        auto* length = panel.findChild<QDoubleSpinBox*>(QStringLiteral("ruleLength"));
        ASSERT_FALSE(length->isHidden());
        EXPECT_NEAR(length->value(), 25.0, 1.0e-6);
        length->setValue(35.0);
        panel.accept();
    });
    ExpectAdded(FeatureType::Sketch3D, 1);
    const auto path = session.ListFeatures().back();
    ASSERT_FALSE(path.curves.IsNull());
    const double corners = 2 * (kPi / 2 * 5 - 10);
    const double length = spark3d::kernel::LengthOf(path.curves);
    EXPECT_GT(length, 100.0 + corners);

    AddSketch("Ring", Drawing().Circle({0, 0}, 2.0));
    ClickAndAccept(QStringLiteral("sweepButton"));
    ExpectAdded(FeatureType::SweepSketch, 3);
    EXPECT_EQ(session.ListFeatures().back().referenceFeatureIds, std::vector{path.id});
    EXPECT_NEAR(Volume(LastBody()), kPi * 4.0 * length, 0.05 * length) << "the bends sweep along their middle";

    Edit(path.name, [&](QDialog& panel) {
        EXPECT_FALSE(panel.findChild<QListWidget*>(QStringLiteral("items"))->isHidden());
        panel.reject();
    });
}

#endif

TEST_F(DesktopFeatureTest, CurvesInSpaceComeFromPanels) {
    ClickAndAccept(QStringLiteral("helixCurveButton"), {{"radius", 10}, {"helixBy", 1}, {"pitch", 5}, {"height", 20}});
    ExpectAdded(FeatureType::Sketch3D, 1);
    EXPECT_NEAR(spark3d::kernel::LengthOf(session.ListFeatures().back().curves), 4 * std::hypot(2 * kPi * 10, 5.0), 0.01);

    const auto box = AddBox(60, 40, 10);
    AddSketch("Mark", Drawing().Chain({{10, 10}, {50, 10}}, false), StandardPlane::XY, 30.0);
    ClickAndUse(QStringLiteral("projectSurfaceButton"), [&](QDialog& panel) {
        auto* source = panel.findChild<QComboBox*>(QStringLiteral("source"));
        source->setCurrentIndex(source->findText(QStringLiteral("Mark")));
        EXPECT_TRUE(panel.findChild<QComboBox*>(QStringLiteral("direction"))->isHidden());
        Accept(panel);
    });
    ExpectAdded(FeatureType::Sketch3D, 4);
    EXPECT_NEAR(spark3d::kernel::LengthOf(session.ListFeatures().back().curves), 40.0, 1.0e-4);

    ClickAndUse(QStringLiteral("intersectionCurveButton"), [&](QDialog& panel) { Accept(panel, {{"offset", 4}}); });
    ExpectAdded(FeatureType::Sketch3D, 5);
    const auto around = session.ListFeatures().back();
    EXPECT_EQ(around.targetBodyId, box);
    EXPECT_NEAR(spark3d::kernel::LengthOf(around.curves), 200.0, 1.0e-4);

    // A closed one can be filled.
    ClickAndUse(QStringLiteral("patchButton"), [&](QDialog& panel) {
        auto* line = panel.findChild<QComboBox*>(QStringLiteral("line"));
        line->setCurrentIndex(line->findText(QString::fromStdString(around.name)));
        Accept(panel);
    });
    ExpectAdded(FeatureType::BoundaryPatch, 6);
    ASSERT_TRUE(session.Undo().ok); // The next change opens the line.
    workspace.RefreshFromDocument();

    Edit(around.name, [&](QDialog& panel) {
        panel.findChild<QComboBox*>(QStringLiteral("where"))->setCurrentIndex(1);
        Select(Face(box, {1, 0, 0}));
        Accept(panel);
    });
    EXPECT_NEAR(spark3d::kernel::LengthOf(session.GetFeature(around.id)->curves), 40.0, 1.0e-4) << status;
}

TEST_F(DesktopFeatureTest, ABridgeJoinsTheNearestEnds) {
    const auto box = AddBox(60, 40, 10);
    AddSketch("Rail", Drawing().Chain({{160, 0}, {110, 0}}, false), StandardPlane::XY, 30.0);
    Select(EdgeAt(box, {30, 0, 10}));
    ClickAndUse(QStringLiteral("bridgeCurveButton"), [&](QDialog& panel) {
        const auto number = [&](const char* name) { return panel.findChild<QDoubleSpinBox*>(QString::fromLatin1(name)); };
        EXPECT_FALSE(panel.findChild<QToolButton*>(QStringLiteral("edge"))->isHidden());
        panel.findChild<QComboBox*>(QStringLiteral("from2"))->setCurrentIndex(1);
        EXPECT_TRUE(panel.findChild<QToolButton*>(QStringLiteral("edge2"))->isHidden());
        EXPECT_NEAR(number("at2")->value(), 100.0, 1.0e-9) << "the end of the rail is nearer";
        panel.findChild<QComboBox*>(QStringLiteral("smoothness"))->setCurrentIndex(0);
        EXPECT_TRUE(number("tension")->isHidden());
        Accept(panel, {{"smoothness2", 0}});
    });
    ExpectAdded(FeatureType::Sketch3D, 3);
    const auto bridge = session.ListFeatures().back();
    EXPECT_EQ(bridge.targetBodyId, box);
    ASSERT_EQ(bridge.referenceFeatureIds.size(), 2u);
    EXPECT_TRUE(bridge.referenceFeatureIds.front().empty());
    const auto corner = session.GetBodyBoundingBox(box).value;
    const double wanted = std::hypot(110.0 - corner.max.x, corner.min.y, 30.0 - corner.max.z);
    EXPECT_NEAR(spark3d::kernel::LengthOf(bridge.curves), wanted, 1.0e-3);

    Edit(bridge.name, [&](QDialog& panel) {
        EXPECT_EQ(panel.findChild<QComboBox*>(QStringLiteral("from2"))->currentIndex(), 1);
        Accept(panel, {{"smoothness", 2}, {"smoothness2", 2}});
    });
    EXPECT_GT(spark3d::kernel::LengthOf(session.GetFeature(bridge.id)->curves), wanted + 0.1) << status;
}

#ifdef SPARK3D_HAS_SKETCH
TEST_F(DesktopFeatureTest, A3DSketchIsClickedInTheView) {
    const auto box = AddBox(40, 40, 40);
    auto* view = new spark3d::viewport::ViewportWidget;
    workspace.AttachViewport(view);
    view->resize(800, 600);
    view->SyncDocument(session);
    view->FitAll();
    ClickAndUse(QStringLiteral("sketch3dButton"), [&](QDialog& panel) {
        const auto click = [&](const spark3d::kernel::Vec3& p) {
            const auto at = spark3d::viewport::ProjectToScreen(view->CaptureCameraState(), view->width(), view->height(), p);
            ASSERT_TRUE(at);
            emit view->PlaceClicked(at->x, at->y);
        };
        const auto bounds = session.GetBodyBoundingBox(box).value;
        const spark3d::kernel::Vec3 corner = bounds.max;
        click(corner);
        click({corner.x, corner.y, corner.z + 25});
        panel.accept();
    });
    ExpectAdded(FeatureType::Sketch3D, 2);
    const auto drawn = session.ListFeatures().back();
    ASSERT_TRUE(drawn.space);
    ASSERT_EQ(drawn.space->points.size(), 2U);
    EXPECT_TRUE(drawn.space->points[0].anchor) << "the corner of the box holds the point";
    EXPECT_FALSE(drawn.space->points[1].anchor);
}

#endif

TEST_F(DesktopFeatureTest, ARestStandsOnAWall) {
    const auto box = AddBox(60, 40, 10);
    AddSketch("Seat", Drawing().Rect({10, 10}, {30, 30}), StandardPlane::XY, 14.0);
    ClickAndAccept(QStringLiteral("restButton"), {{"thickness", 3}});
    ExpectAdded(FeatureType::Rest, 3);
    EXPECT_NEAR(Volume(box), 24000.0 + 400 * 4 - 14 * 14 * 11, 1.0e-3) << "hollow from below";
}

TEST_F(DesktopFeatureTest, AFlatDrawingBecomesAPart) {
    Drawing views;
    views.Rect({0, 0}, {60, 30});
    views.Rect({0, 50}, {60, 90}).Circle({30, 70}, 8);
    AddSketch("Drawing", views, StandardPlane::XY, 0.0);
    ClickAndUse("partFromDrawingButton", [&](QDialog& panel) {
        EXPECT_EQ(panel.findChild<QComboBox*>("view1")->currentIndex(), 1) << "the front";
        EXPECT_EQ(panel.findChild<QComboBox*>("view2")->currentIndex(), 3) << "the top";
        EXPECT_FALSE(panel.findChild<QComboBox*>("view3")->isVisibleTo(&panel));
        EXPECT_FALSE(panel.findChild<QWidget*>("depth")->isVisibleTo(&panel));
        Accept(panel, {});
    });
    ExpectAdded(FeatureType::ExtrudeSketch, 5);
    EXPECT_NEAR(Volume(session.ListBodies().at(0).id), 60 * 40 * 30 - 3.14159265 * 64 * 30, 1.0e-2);
}

TEST_F(DesktopFeatureTest, ADrawingWithViewsThatDisagreeMakesNoPart) {
    Drawing views;
    views.Rect({0, 0}, {80, 30});
    views.Rect({1, 50}, {79, 90}).Circle({30, 70}, 8); // 2 mm narrower than the front
    AddSketch("Drawing", views, StandardPlane::XY, 0.0);
    ClickAndUse("partFromDrawingButton", [&](QDialog& panel) {
        static_cast<QDialog&>(panel).accept();
        EXPECT_TRUE(panel.isVisible());
        const QString message = panel.findChild<QLabel*>("panelMessage")->text();
        EXPECT_TRUE(message.contains("80") && message.contains("78")) << message.toStdString();
        panel.reject();
    });
    EXPECT_EQ(session.ListFeatures().size(), 1U);
}

TEST_F(DesktopFeatureTest, TheBorderOfASheetIsNoPart) {
    Drawing views;
    views.Rect({-50, -50}, {250, 160});
    views.Rect({0, 0}, {60, 30});
    views.Rect({0, 50}, {60, 90});
    AddSketch("Drawing", views, StandardPlane::XY, 0.0);
    ClickAndUse("partFromDrawingButton", [&](QDialog& panel) {
        static_cast<QDialog&>(panel).accept();
        EXPECT_TRUE(panel.isVisible());
        const QString message = panel.findChild<QLabel*>("panelMessage")->text();
        EXPECT_TRUE(message.contains("border")) << message.toStdString();
        panel.reject();
    });
    EXPECT_EQ(session.ListFeatures().size(), 1U);
}

TEST_F(DesktopFeatureTest, AMoldedPartTakesARib) {
    const auto box = AddBox(60, 40, 20);
    Select(Face(box, up));
    ClickAndAccept(QStringLiteral("moldedPartButton"), {{"thickness", 2}});
    ExpectAdded(FeatureType::MoldedPart, 2);
    const double shell = 60 * 40 * 20 - 56 * 36 * 18;
    EXPECT_NEAR(Volume(box), shell, 1.0e-6);
    AddSketch("Line", Drawing().Chain({{0, 20}, {60, 20}}, false), StandardPlane::XY, 20.0);
    ClickAndUse("moldedElementButton", [&](QDialog& panel) {
        panel.findChild<QComboBox*>("kind")->setCurrentIndex(2);
        EXPECT_TRUE(panel.findChild<QWidget*>("thickness")->isVisibleTo(&panel));
        EXPECT_FALSE(panel.findChild<QWidget*>("distance")->isVisibleTo(&panel));
        Accept(panel, {{"thickness", 1}});
    });
    ExpectAdded(FeatureType::MoldedElement, 4);
    EXPECT_NEAR(Volume(box), shell + 56 * 18, 1.0e-6);
}

TEST_F(DesktopFeatureTest, SketchesDriveHolesRibsAndEmboss) {
    const auto box = AddBox(60, 40, 10);
    AddSketch("Places", Drawing().Mark({10, 10}).Mark({50, 10}).Mark({30, 30}), StandardPlane::XY, 10.0);
    ClickAndUse(QStringLiteral("holeButton"), [&](QDialog& panel) {
        EXPECT_EQ(panel.findChild<QComboBox*>(QStringLiteral("place"))->currentIndex(), 1);
        Accept(panel, {{"diameter", 4}, {"extent", 1}});
    });
    ExpectAdded(FeatureType::Hole, 3);
    EXPECT_NEAR(Volume(box), 24000.0 - 3.0 * kPi * 4.0 * 10.0, 1.0e-3);

    const double drilled = Volume(box);
    AddSketch("Mark", Drawing().Rect({25, 5}, {35, 15}), StandardPlane::XY, 10.0);
    Select(Face(box, up));
    ClickAndAccept(QStringLiteral("embossButton"), {{"depth", 2}});
    ExpectAdded(FeatureType::Emboss, 5);
    EXPECT_NEAR(Volume(box), drilled + 200.0, 1.0e-3);
}

TEST_F(DesktopFeatureTest, AHoleGoesIntoARoundFace) {
    FeatureNode round;
    round.type = FeatureType::Cylinder;
    round.parameters = {{"radius", 20}, {"height", 40}};
    ASSERT_TRUE(session.AddFeature(round).ok);
    workspace.RefreshFromDocument();
    const auto body = LastBody();
    const double whole = Volume(body);
    Select(RoundFace(body));
    ClickAndUse(QStringLiteral("holeButton"), [&](QDialog& panel) {
        EXPECT_TRUE(panel.findChild<QWidget*>(QStringLiteral("angle"))->isVisibleTo(&panel));
        Accept(panel, {{"diameter", 4}, {"depth", 10}, {"pointAngle", 0}, {"angle", 90}, {"offsetU", 5}});
    });
    ExpectAdded(FeatureType::Hole, 2);
    EXPECT_EQ(session.ListFeatures().back().parameters.at("angleDeg"), 90.0);
    EXPECT_NEAR(whole - Volume(body), 40.0 * kPi, 0.5);

    // A flat face has no angle.
    Select(Face(body, up));
    ClickAndUse(QStringLiteral("holeButton"), [&](QDialog& panel) {
        EXPECT_FALSE(panel.findChild<QWidget*>(QStringLiteral("angle"))->isVisibleTo(&panel));
        Accept(panel, {{"diameter", 4}, {"depth", 5}});
    });
    ExpectAdded(FeatureType::Hole, 3);
    EXPECT_FALSE(session.ListFeatures().back().parameters.contains("angleDeg"));
}

TEST_F(DesktopFeatureTest, AThreadedHoleIsChosenByItsSize) {
    const auto box = AddBox(40, 40, 20);
    Select(Face(box, up));
    ClickAndUse(QStringLiteral("holeButton"), [&](QDialog& panel) {
        panel.findChild<QComboBox*>(QStringLiteral("use"))->setCurrentIndex(2);
        auto* size = panel.findChild<QComboBox*>(QStringLiteral("threadSize"));
        EXPECT_EQ(size->currentText(), QStringLiteral("M6 x 1")); // The nearest to the plain hole
        size->setCurrentText(QStringLiteral("M8 x 1.25"));
        Accept(panel, {{"extent", 1}});
    });
    ExpectAdded(FeatureType::Hole, 2);
    EXPECT_NEAR(Volume(box), 32000.0 - kPi * 3.375 * 3.375 * 20.0, 1.0e-3);

    // Editing finds the size again, and "Simple" makes a plain hole.
    const auto hole = session.ListFeatures().back();
    Edit(hole.name, [&](QDialog& panel) {
        EXPECT_EQ(panel.findChild<QComboBox*>(QStringLiteral("threadSize"))->currentText(), QStringLiteral("M8 x 1.25"));
        panel.findChild<QComboBox*>(QStringLiteral("use"))->setCurrentIndex(0);
        Accept(panel, {{"diameter", 8}});
    });
    EXPECT_NEAR(Volume(box), 32000.0 - kPi * 16.0 * 20.0, 1.0e-3);
    EXPECT_FALSE(session.GetFeature(hole.id)->parameters.contains("tapped"));
}

TEST_F(DesktopFeatureTest, EdgesAndScrewsSetAHole) {
    const auto box = AddBox(60, 40, 20);
    Select(Face(box, up));
    ClickAndUse(QStringLiteral("holeButton"), [&](QDialog& panel) {
        Select(EdgeAt(box, {30, 0, 20}), true); // The field for edges takes over once there is a face.
        EXPECT_NEAR(panel.findChild<QDoubleSpinBox*>(QStringLiteral("edgeDistance1"))->value(), 20.0, 1.0e-6);
        Select(EdgeAt(box, {0, 20, 20}), true);
        EXPECT_NEAR(panel.findChild<QDoubleSpinBox*>(QStringLiteral("edgeDistance2"))->value(), 30.0, 1.0e-6);
        panel.findChild<QComboBox*>(QStringLiteral("use"))->setCurrentIndex(1);
        panel.findChild<QComboBox*>(QStringLiteral("type"))->setCurrentIndex(1);
        panel.findChild<QComboBox*>(QStringLiteral("screwSize"))->setCurrentText(QStringLiteral("M8"));
        Accept(panel, {{"extent", 1}, {"edgeDistance1", 12}, {"edgeDistance2", 15}});
    });
    ExpectAdded(FeatureType::Hole, 2);
    // DIN 974-1: 15 mm wide and 8.6 mm deep, over a hole of 9 mm
    EXPECT_NEAR(Volume(box), 48000.0 - kPi * (56.25 * 8.6 + 20.25 * 11.4), 1.0e-3);
    const auto corner = session.GetBodyBoundingBox(box).value.min;
    for (const auto& face : session.ListFaces(box)) {
        if (face.info.surfaceType == spark3d::kernel::FaceSurfaceType::Cylinder) {
            EXPECT_NEAR(face.info.centroid.x - corner.x, 15.0, 1.0e-6);
            EXPECT_NEAR(face.info.centroid.y - corner.y, 12.0, 1.0e-6);
        }
    }
    Edit(session.ListFeatures().back().name, [&](QDialog& panel) { // It finds the screw again.
        EXPECT_EQ(panel.findChild<QComboBox*>(QStringLiteral("screwSize"))->currentText(), QStringLiteral("M8"));
        Accept(panel, {{"fit", 0}});
    });
    EXPECT_NEAR(Volume(box), 48000.0 - kPi * (56.25 * 8.6 + 17.64 * 11.4), 1.0e-3);
}

TEST_F(DesktopFeatureTest, AThreadTakesTheSizeOfItsHole) {
    const auto box = AddBox(40, 40, 20);
    Select(Face(box, up));
    ClickAndAccept(QStringLiteral("holeButton"), {{"diameter", 6.8}, {"extent", 1}});
    Select(RoundFace(box));
    ClickAndUse(QStringLiteral("threadButton"), [&](QDialog& panel) {
        EXPECT_EQ(panel.findChild<QComboBox*>(QStringLiteral("threadSize"))->currentText(), QStringLiteral("M8 x 1.25"));
        EXPECT_EQ(panel.findChild<QComboBox*>(QStringLiteral("threadClass"))->currentText(), QStringLiteral("6H"));
        Accept(panel, {{"thread", 2}});
        EXPECT_EQ(panel.findChild<QComboBox*>(QStringLiteral("threadClass"))->currentText(), QStringLiteral("2B"));
    });
    const auto thread = session.ListFeatures().back();
    EXPECT_EQ(thread.type, FeatureType::Thread);
    EXPECT_EQ(thread.parameters.at("standard"), 1.0);
    EXPECT_FALSE(thread.parameters.contains("length")); // All of the hole
}

TEST_F(DesktopFeatureTest, AShellGetsAThickerWallInThePanel) {
    const auto box = AddBox(40, 30, 20);
    Select(Face(box, up));
    ClickAndUse(QStringLiteral("shellButton"), [&](QDialog& panel) {
        panel.findChild<QCheckBox*>(QStringLiteral("unequal"))->setChecked(true);
        panel.findChild<QToolButton*>(QStringLiteral("otherFaces"))->click();
        Select(Face(box, {1, 0, 0}));
        Accept(panel, {{"thickness", 2}, {"otherThickness", 5}});
    });
    ExpectAdded(FeatureType::Shell, 2);
    EXPECT_NEAR(Volume(box), 24000.0 - 33.0 * 26.0 * 18.0, 1.0e-3);
    Edit(session.ListFeatures().back().name, [&](QDialog& panel) { Accept(panel, {{"unequal", 0}}); });
    EXPECT_NEAR(Volume(box), 24000.0 - 36.0 * 26.0 * 18.0, 1.0e-3);
}

TEST_F(DesktopFeatureTest, CopiesAreLeftOutInThePanel) {
    const auto box = AddBox(10, 10, 10);
    Select(box);
    ClickAndUse(QStringLiteral("rectangularPatternButton"), [&](QDialog& panel) {
        panel.findChild<QCheckBox*>(QStringLiteral("leaveOut"))->setChecked(true);
        auto* copies = panel.findChild<QListWidget*>(QStringLiteral("copies"));
        ASSERT_EQ(copies->count(), 5); // Three columns and two rows
        copies->item(3)->setCheckState(Qt::Unchecked);
        Accept(panel, {{"spacingX", 20}, {"spacingY", 20}, {"countX", 4}});
        EXPECT_EQ(copies->count(), 7);
    });
    ExpectAdded(FeatureType::PatternRectangular, 2);
    EXPECT_NEAR(Volume(box), 7000.0, 1.0e-6);
    EXPECT_EQ(session.ListFeatures().back().skippedCopies, std::vector<int>{spark3d::document::PatternCopy(1, 1)});
}

TEST_F(DesktopFeatureTest, APatternTakesSeveralBodies) {
    const auto bolt = AddBox(10, 10, 10);
    const auto washer = AddBox(10, 10, 5, {0, 20, 0});
    Select(bolt);
    Select(washer, true);
    ClickAndAccept(QStringLiteral("rectangularPatternButton"), {{"spacingX", 20}, {"countX", 3}, {"countY", 1}});
    ASSERT_EQ(session.ListFeatures().size(), 4u) << Error();
    EXPECT_NEAR(Volume(bolt), 3000.0, 1.0e-6);
    EXPECT_NEAR(Volume(washer), 1500.0, 1.0e-6);
    Run("edit.undo");
    EXPECT_EQ(session.ListFeatures().size(), 2u) << "one step for both";
}

TEST_F(DesktopFeatureTest, ClicksInTheBrowserCollectBodies) {
    std::vector<std::string> bodies;
    for (int i = 0; i < 4; ++i) {
        bodies.push_back(AddBox(10, 10, 10, {0, 20.0 * i, 0}));
    }
    workspace.RefreshFromDocument();
    auto* tree = workspace.findChild<QTreeWidget*>(QStringLiteral("modelBrowser"));
    std::vector<QTreeWidgetItem*> rows;
    for (const auto& body : bodies) {
        const auto found = tree->findItems(workspace.NameOfPart(body), Qt::MatchExactly | Qt::MatchRecursive);
        ASSERT_FALSE(found.isEmpty()) << body;
        rows.push_back(found.front());
    }
    const auto click = [tree](QTreeWidgetItem* row, bool withCtrl = false) {
        tree->setCurrentItem(row, 0, withCtrl ? QItemSelectionModel::Toggle : QItemSelectionModel::ClearAndSelect);
        emit tree->itemClicked(row, 0);
    };
    click(rows[0]);
    click(rows[1], true);
    click(rows[2], true);
    ClickAndUse(QStringLiteral("rectangularPatternButton"), [&](QDialog& panel) {
        const auto* field = panel.findChild<QToolButton*>(QStringLiteral("targetBody"));
        const auto count = [&]() { return static_cast<spark3d::ui::desktop::ParameterDialog&>(panel).ActiveField()->items.size(); };
        ASSERT_TRUE(field->isChecked());
        EXPECT_EQ(count(), 3u) << "all that were selected before";
        click(rows[3]);
        EXPECT_EQ(count(), 4u) << "a click adds";
        click(rows[3]);
        EXPECT_EQ(count(), 3u) << "and takes out again";
        click(rows[0]);
        EXPECT_EQ(count(), 2u);
        click(rows[3], true);
        EXPECT_EQ(count(), 4u) << "both rows";
        EXPECT_TRUE(field->isChecked());
        panel.reject();
    });
}

TEST_F(DesktopFeatureTest, PlusKeepsTheValuesOfAHole) {
    const auto box = AddBox(80, 80, 20);
    Select(Face(box, up));
    bool sawNext = false;
    std::function<void(int, std::function<void(QDialog&)>)> whenOpen;
    whenOpen = [&](int tries, std::function<void(QDialog&)> use) {
        QTimer::singleShot(50, &workspace, [&whenOpen, this, tries, use = std::move(use)]() {
            if (auto* panel = OpenPanel()) {
                use(*panel);
            } else if (tries > 0) {
                whenOpen(tries - 1, use); // The model is still being rebuilt.
            }
        });
    };
    whenOpen(100, [&](QDialog& panel) {
        panel.findChild<QDoubleSpinBox*>(QStringLiteral("diameter"))->setValue(13.5);
        panel.findChild<QDoubleSpinBox*>(QStringLiteral("offsetU"))->setValue(20.0);
        whenOpen(100, [&](QDialog& next) {
            sawNext = true;
            EXPECT_NEAR(next.findChild<QDoubleSpinBox*>(QStringLiteral("diameter"))->value(), 13.5, 1.0e-9);
            EXPECT_NEAR(next.findChild<QDoubleSpinBox*>(QStringLiteral("offsetU"))->value(), 0.0, 1.0e-9) << "two holes in one place";
            next.reject();
        });
        panel.findChild<QPushButton*>(QStringLiteral("repeatButton"))->click();
    });
    Click(QStringLiteral("holeButton"));
    EXPECT_TRUE(QTest::qWaitFor([&]() { return sawNext; }, 6000)) << status;
    EXPECT_EQ(session.ListFeatures().size(), 2u) << Error();
    // A hole that is started afresh has the usual values.
    Select(Face(box, up));
    ClickAndUse(QStringLiteral("holeButton"), [](QDialog& panel) {
        EXPECT_NE(panel.findChild<QDoubleSpinBox*>(QStringLiteral("diameter"))->value(), 13.5);
        panel.reject();
    });
}

TEST_F(DesktopFeatureTest, SplitFaceDividesTheSelectedFace) {
    const auto box = AddBox(40, 40, 20);
    const double left = session.GetBodyBoundingBox(box).value.min.x;
    Select(Face(box, up));
    ClickAndAccept(QStringLiteral("splitFaceButton"), {{"plane", 0}, {"offset", left + 10.0}});
    ExpectAdded(FeatureType::SplitFace, 2);
    EXPECT_EQ(session.ListFaces(box).size(), 7u);
    EXPECT_NEAR(Volume(box), 32000.0, 1.0e-6);
}

TEST_F(DesktopFeatureTest, BodiesAreCombinedSplitMovedAndScaled) {
    const auto first = AddBox(10, 10, 10);
    const auto second = AddBox(10, 10, 10, {5, 0, 0});
    Select(first);
    ClickAndAccept(QStringLiteral("combineButton")); // The other of two bodies is filled in.
    ExpectAdded(FeatureType::CombineBodies, 3);
    ASSERT_EQ(session.ListBodies().size(), 1u);
    EXPECT_NEAR(Volume(first), 1500.0, 1.0e-6);

    ClickAndAccept(QStringLiteral("splitBodyButton"), {{"plane", 2}, {"offset", 4}});
    ExpectAdded(FeatureType::SplitBody, 4);
    ASSERT_EQ(session.ListBodies().size(), 2u);
    EXPECT_NEAR(Volume(first), 900.0, 1.0e-6); // The front side keeps the name.
    EXPECT_NEAR(Volume(LastBody()), 600.0, 1.0e-6);

    Select(first);
    ClickAndAccept(QStringLiteral("moveBodyButton"), {{"x", 100}});
    ExpectAdded(FeatureType::MoveBody, 5);
    EXPECT_NEAR(session.GetBodyBoundingBox(first).value.min.x, 100.0, 1.0e-3);
    ClickAndAccept(QStringLiteral("scaleBodyButton"), {{"factor", 2}, {"x", 100}});
    ExpectAdded(FeatureType::ScaleBody, 6);
    EXPECT_NEAR(Volume(first), 7200.0, 1.0e-3);
}

TEST_F(DesktopFeatureTest, PatternsRepeatChosenFeatures) {
    const auto box = AddBox(100, 40, 10);
    Select(Face(box, up));
    ClickAndAccept(QStringLiteral("holeButton"), {{"diameter", 4}, {"extent", 1}, {"offsetU", -10}, {"offsetV", -40}});
    ASSERT_EQ(session.ListFeatures().size(), 2u) << Error();
    const double oneHole = 40000.0 - Volume(box);

    // A selected face of the hole means that the hole is repeated.
    Select(RoundFace(box));
    ClickAndUse(QStringLiteral("rectangularPatternButton"), [&](QDialog& panel) {
        EXPECT_EQ(panel.findChild<QComboBox*>(QStringLiteral("repeat"))->currentIndex(), 1);
        Accept(panel, {{"countX", 4}, {"spacingX", 20}, {"countY", 1}});
    });
    ExpectAdded(FeatureType::PatternRectangular, 3);
    EXPECT_NEAR(Volume(box), 40000.0 - 4.0 * oneHole, 1.0e-3);

    ASSERT_TRUE(session.Undo().ok);
    AddSketch("Row", Drawing().Chain({{10, 30}, {70, 30}}, false), StandardPlane::XY, 10.0);
    Select(box);
    ClickAndUse(QStringLiteral("pathPatternButton"), [&](QDialog& panel) {
        EXPECT_EQ(panel.findChild<QComboBox*>(QStringLiteral("repeat"))->currentIndex(), 0);
        panel.findChild<QComboBox*>(QStringLiteral("repeat"))->setCurrentIndex(1);
        CheckInList(panel, "features", "Hole1");
        Accept(panel, {{"count", 4}});
    });
    ExpectAdded(FeatureType::PatternPath, 4);
    EXPECT_NEAR(Volume(box), 40000.0 - 4.0 * oneHole, 1.0e-3);

    // Fillets, chamfers and slots can be repeated too.
    std::string rim;
    for (const auto& edge : session.ListEdges(box)) {
        rim = edge.info.midpoint.x < 1.0e-6 && edge.info.midpoint.z > 9.9 ? edge.id : rim;
    }
    FeatureNode round;
    round.type = FeatureType::Fillet;
    round.name = "Round";
    round.targetBodyId = box;
    round.targetEdgeIds = {rim};
    round.parameters = {{"radius", 2}};
    ASSERT_TRUE(session.AddFeature(round).ok);
    FeatureNode slot;
    slot.type = FeatureType::Slot;
    slot.name = "Slot1";
    slot.targetBodyId = box;
    slot.targetFaceId = Face(box, up);
    slot.parameters = {{"length", 8}, {"width", 3}, {"depth", 2}};
    ASSERT_TRUE(session.AddFeature(slot).ok);
    workspace.RefreshFromDocument();
    const double before = Volume(box);
    Select(box);
    ClickAndUse(QStringLiteral("mirrorButton"), [&](QDialog& panel) {
        panel.findChild<QComboBox*>(QStringLiteral("repeat"))->setCurrentIndex(1);
        CheckInList(panel, "features", "Round");
        EXPECT_EQ(panel.findChild<QListWidget*>(QStringLiteral("features"))->findItems(QStringLiteral("Slot1"), Qt::MatchExactly).size(), 1);
        panel.reject();
    });
    EXPECT_NEAR(Volume(box), before, 1.0e-9);
}

TEST_F(DesktopFeatureTest, EditingAHoleOfAnOlderDocumentLeavesItInPlace) {
    const auto box = AddBox(80, 50, 8);
    const auto drill = [&](const char* name, double diameter, double v) {
        FeatureNode hole;
        hole.type = FeatureType::Hole;
        hole.name = name;
        hole.targetBodyId = box;
        hole.targetFaceId = Face(box, up);
        hole.parameters = {{param::kDiameter, diameter}, {param::kThroughAll, 1.0}, {param::kOffsetV, v}};
        hole.placedFromArea = true;
        return Add(hole);
    };
    const auto placeOf = [&](double diameter) {
        for (const auto& e : session.ListEdges(box)) {
            if (e.info.closed && std::abs(2.0 * e.info.radius - diameter) < 1.0e-6) {
                return e.info.center.x;
            }
        }
        return -1.0;
    };
    drill("First", 9.0, -14.0);
    const auto second = drill("Second", 10.0, 20.0);
    const double before = placeOf(10.0);
    EXPECT_GT(before, 60.1) << "the first hole moved the center of the area";

    Edit("Second", [&](QDialog& panel) { Accept(panel, {{"diameter", 7}}); });
    EXPECT_NEAR(placeOf(7.0), before, 1.0e-6) << status;
    EXPECT_FALSE(session.GetFeature(second)->placedFromArea);

    // Now it no longer depends on the first hole.
    auto first = *session.GetFeature(session.ListFeatures().at(1).id);
    first.parameters[param::kDiameter] = 20.0;
    ASSERT_TRUE(session.UpdateFeature(first).ok);
    EXPECT_NEAR(placeOf(7.0), before, 1.0e-6);
}

TEST_F(DesktopFeatureTest, EdgesOfAFilletCanBePickedAgain) {
    const auto box = AddBox(40, 40, 20);
    const auto upright = [](double x, double y) {
        return [x, y](const spark3d::kernel::EdgeInfo& e) {
            return std::abs(e.start.x - x) + std::abs(e.end.x - x) + std::abs(e.start.y - y) + std::abs(e.end.y - y) < 1.0e-6;
        };
    };
    Select(EdgeWhere(box, upright(0, 0)));
    ClickAndAccept(QStringLiteral("filletButton"), {{"radius", 4}});
    const double one = 32000.0 - Volume(box);
    EXPECT_GT(one, 1.0);

    Edit("Fillet1", [&](QDialog& panel) {
        // The edge that the fillet replaced is there again.
        EXPECT_EQ(panel.findChild<QToolButton*>(QStringLiteral("edges"))->text(), QStringLiteral("1 edge of Solid1"));
        Select(EdgeWhere(box, upright(40, 40)), true);
        EXPECT_EQ(panel.findChild<QToolButton*>(QStringLiteral("edges"))->text(), QStringLiteral("2 edges of Solid1"));
        Accept(panel);
    });
    EXPECT_NEAR(32000.0 - Volume(box), 2.0 * one, 1.0e-3) << status;
}

TEST_F(DesktopFeatureTest, AChangeThatBreaksLaterFeaturesIsAskedAbout) {
    const auto box = AddBox(40, 40, 20);
    Select(Face(box, up));
    ClickAndAccept(QStringLiteral("holeButton"), {{"diameter", 4}, {"extent", 1}, {"offsetU", 15}});
    ASSERT_EQ(session.ListFeatures().size(), 2u) << Error();
    auto name = session.ListFeatures().front();
    name.name = "Block";
    ASSERT_TRUE(session.UpdateFeature(name).ok);
    workspace.RefreshFromDocument();

    const auto shrink = [&](QMessageBox::StandardButton answer) {
        Edit("Block", [&](QDialog& panel) {
            panel.findChild<QDoubleSpinBox*>(QStringLiteral("dx"))->setValue(10.0);
            panel.findChild<QDoubleSpinBox*>(QStringLiteral("dy"))->setValue(10.0);
            Answer(answer);
            Accept(panel);
        });
    };
    shrink(QMessageBox::Cancel);
    EXPECT_GT(Volume(box), 30000.0);
    shrink(QMessageBox::Yes);
    EXPECT_NEAR(Volume(box), 2000.0, 1.0e-6);
    EXPECT_FALSE(session.ListFeatures().back().error.empty());
    EXPECT_NE(Row("Hole1")->toolTip(0).indexOf("no longer works"), -1);
}

TEST_F(DesktopFeatureTest, DeletingASketchOffersToDeleteWhatNeedsIt) {
    AddSketch("Base", Drawing().Rect({0, 0}, {20, 10}));
    ClickAndAccept(QStringLiteral("extrudeButton"), {{"distance", 5}});
    auto* browser = workspace.findChild<QTreeWidget*>(QStringLiteral("modelBrowser"));
    const auto remove = [&](QMessageBox::StandardButton answer) {
        // Without a window manager, a closed message box does not give the focus back.
        workspace.activateWindow();
        ASSERT_TRUE(QTest::qWaitForWindowActive(&workspace));
        browser->setFocus();
        browser->setCurrentItem(Row("Base"));
        Answer(answer);
        workspace.findChild<QAction*>(QStringLiteral("model.delete_heal"))->trigger();
    };
    remove(QMessageBox::Cancel);
    EXPECT_EQ(session.ListFeatures().size(), 2u);
    remove(QMessageBox::Yes);
    EXPECT_TRUE(session.ListFeatures().empty()) << status;
}

TEST_F(DesktopFeatureTest, HistoryIsRolledBackAndReorderedByDragging) {
    AddNamedBox();
    AddCylinder();
    ASSERT_EQ(Names(), (std::vector<std::string>{"Box1", "Cylinder1"}));
    Drag("End of Part", "Cylinder1");
    EXPECT_EQ(session.ListBodies().size(), 1u) << status;
    EXPECT_NE(Row("Cylinder1")->toolTip(0).indexOf("Not active"), -1);

    Select(session.ListBodies().front().id);
    ClickAndAccept(QStringLiteral("scaleBodyButton")); // Goes in at the marker.
    EXPECT_EQ(Names(), (std::vector<std::string>{"Box1", "Scale1", "Cylinder1"}));

    Run("edit.undo");
    Run("edit.undo");
    EXPECT_EQ(session.ListBodies().size(), 2u);
    Drag("Cylinder1", "Box1");
    EXPECT_EQ(Names(), (std::vector<std::string>{"Cylinder1", "Box1"})) << status;
    EXPECT_EQ(session.ListBodies().size(), 2u);
}

TEST_F(DesktopFeatureTest, TheParameterTableChangesTheModel) {
    const auto use = [&](const std::function<void(QDialog&, QTableWidget&)>& act) {
        bool done = false;
        QTimer::singleShot(0, [&]() {
            auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            ASSERT_NE(dialog, nullptr);
            act(*dialog, *dialog->findChild<QTableWidget*>(QStringLiteral("parameterTable")));
            dialog->accept();
            done = true;
        });
        Click(QStringLiteral("parametersButton"));
        EXPECT_TRUE(done);
    };
    const auto type = [](QTableWidget& table, int row, int column, const char* text) {
        table.item(row, column)->setText(QString::fromLatin1(text));
        QApplication::processEvents();
    };
    use([&](QDialog& dialog, QTableWidget& table) {
        dialog.findChild<QPushButton*>(QStringLiteral("addParameter"))->click();
        ASSERT_EQ(table.rowCount(), 1);
        type(table, 0, 0, "width");
        type(table, 0, 1, "2 * 15");
        EXPECT_EQ(table.item(0, 2)->text(), QStringLiteral("30"));
        EXPECT_EQ(dialog.findChild<QLabel*>(QStringLiteral("parameterProblem"))->text(), QString());
    });
    AddNamedBox();
    Edit("Box1", [&](QDialog& panel) {
        Type(panel, "dx", QStringLiteral("width"));
        Accept(panel, {{"dy", 10}, {"dz", 10}});
    });
    EXPECT_NEAR(Volume(LastBody()), 3000.0, 1.0e-6) << Error();
    use([&](QDialog& dialog, QTableWidget& table) {
        const auto* problem = dialog.findChild<QLabel*>(QStringLiteral("parameterProblem"));
        type(table, 0, 1, "nonsense +");
        EXPECT_FALSE(problem->text().isEmpty());
        EXPECT_EQ(table.item(0, 1)->text(), QStringLiteral("2 * 15")); // Put back
        type(table, 0, 1, "40");
        EXPECT_TRUE(problem->text().isEmpty()) << problem->text().toStdString();
        type(table, 0, 0, "wide");
        table.setCurrentCell(0, 0);
        dialog.findChild<QPushButton*>(QStringLiteral("deleteParameter"))->click();
        EXPECT_FALSE(problem->text().isEmpty()); // The box still uses it.
        EXPECT_EQ(table.rowCount(), 1);
    });
    EXPECT_NEAR(Volume(LastBody()), 4000.0, 1.0e-6);
    EXPECT_EQ(session.ListFeatures().back().formulas.at("dx"), "wide");
}

class DesktopSheetTest : public DesktopFeatureTest {
protected:
    DesktopSheetTest() {
        Write("width,30\n");
        FeatureNode box;
        box.type = FeatureType::Box;
        box.parameters = {{"dx", 10.0}, {"dy", 10.0}, {"dz", 10.0}};
        box.formulas = {{"dx", "width"}};
        EXPECT_TRUE(session.SetGlobalParameter("width", "10").ok);
        EXPECT_TRUE(session.SetGlobalParameter("own", "5").ok);
        Add(box);
        QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    }

    void Write(const char* text) {
        QFile file(sheet);
        ASSERT_TRUE(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        file.write(text);
    }

    void ChooseFile(const QString& button, const QString& file) {
        ClickAndUse(button, [&](QDialog& dialog) { Choose(dialog, file); });
    }

    static void Choose(QDialog& dialog, const QString& file) {
        auto* files = qobject_cast<QFileDialog*>(&dialog);
        ASSERT_NE(files, nullptr);
        files->findChild<QLineEdit*>()->setText(file);
        dialog.accept();
    }

    bool WidthBecomes(double width) {
        return QTest::qWaitFor([&]() { return std::abs(Volume(LastBody()) - width * 100.0) < 1.0e-6; }, 5000);
    }

    QTemporaryDir folder;
    QString sheet = folder.filePath(QStringLiteral("sizes.csv"));
    QString part = folder.filePath(QStringLiteral("part.spark3d"));
};

TEST_F(DesktopSheetTest, ALayupIsListedAndLaidFlat) {
    const auto plate = AddBox(100, 60, 10);
    AddSketch("Patch", Drawing().Rect({20, 10}, {60, 50}), StandardPlane::XY, 0.0);
    Select(Face(plate, up));
    ClickAndUse("compositeButton", [&](QDialog& panel) {
        auto* plies = panel.findChild<QTableWidget*>("plies");
        ASSERT_EQ(plies->rowCount(), 1);
        panel.findChild<QToolButton*>("addPly")->click();
        ASSERT_EQ(plies->rowCount(), 2);
        ASSERT_EQ(plies->currentRow(), 1);
        panel.findChild<QDoubleSpinBox*>("plyAngle")->setValue(45);
        EXPECT_TRUE(panel.findChild<QLabel*>("facts")->text().contains("Not balanced"));
        panel.findChild<QToolButton*>("addPly")->click();
        panel.findChild<QDoubleSpinBox*>("plyAngle")->setValue(-45);
        panel.findChild<QToolButton*>("mirrorPlies")->click();
        ASSERT_EQ(plies->rowCount(), 6);
        const auto facts = panel.findChild<QLabel*>("facts")->text();
        EXPECT_FALSE(facts.contains("Not")) << facts.toStdString();
        plies->setCurrentCell(5, 0);
        panel.findChild<QToolButton*>("addPly")->click();
        auto* outline = panel.findChild<QComboBox*>("plyOutline");
        outline->setCurrentIndex(outline->count() - 1);
        EXPECT_EQ(plies->item(6, 3)->text(), "Patch");
        EXPECT_EQ(plies->item(1, 3)->text(), "All");
        Accept(panel, {});
    });
    const auto layup = session.ListFeatures().back();
    ASSERT_EQ(layup.type, FeatureType::CompositeLayup) << Error();
    EXPECT_NEAR(Volume(layup.outputBodyId), 6000 * 1.5 + 1600 * 0.25, 1.0e-3);

    const QString patterns = folder.filePath("layers.dxf");
    const QString list = folder.filePath("layers.csv");
    ClickAndUse("plyPatternsButton", [&](QDialog& dialog) {
        auto* table = dialog.findChild<QTableWidget*>("plyTable");
        ASSERT_EQ(table->rowCount(), 7);
        EXPECT_EQ(table->item(0, 4)->text(), "60.0");
        EXPECT_EQ(table->item(6, 4)->text(), "16.0");
        EXPECT_FALSE(dialog.findChild<QLabel*>("plyPicture")->pixmap().isNull());
        const auto save = [&](const char* button, const QString& file) {
            QTimer::singleShot(0, [&]() {
                auto* files = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
                ASSERT_NE(files, nullptr);
                Choose(*files, file);
            });
            dialog.findChild<QPushButton*>(button)->click();
        };
        save("savePlyPatterns", patterns);
        save("savePlyList", list);
        dialog.reject();
    });
    QFile dxf(patterns);
    ASSERT_TRUE(dxf.open(QIODevice::ReadOnly));
    EXPECT_GT(dxf.readAll().count("LINE"), 7 * 4);
    QFile csv(list);
    ASSERT_TRUE(csv.open(QIODevice::ReadOnly));
    EXPECT_EQ(csv.readAll().count('\n'), 8);
}

TEST_F(DesktopSheetTest, TheModelFollowsTheSpreadsheet) {
    ChooseFile(QStringLiteral("linkSheetButton"), sheet);
    EXPECT_NEAR(Volume(LastBody()), 3000.0, 1.0e-6) << status;
    EXPECT_EQ(status, "Updated from sizes.csv: width = 30");

    Write("width,2,in\nextra,4\n");
    EXPECT_TRUE(WidthBecomes(50.8)) << status;
    EXPECT_EQ(session.ListGlobalParameters().size(), 3u);

    // The way spreadsheet programs save: a new file takes the place of the old one.
    for (const char* text : {"width,60\n", "width,70\n"}) {
        const QString next = folder.filePath(QStringLiteral("next.tmp"));
        QFile file(next);
        ASSERT_TRUE(file.open(QIODevice::WriteOnly));
        file.write(text);
        file.close();
        ASSERT_TRUE(QFile::remove(sheet));
        ASSERT_TRUE(QFile::rename(next, sheet));
        EXPECT_TRUE(WidthBecomes(QByteArray(text).mid(6, 2).toDouble())) << status;
    }
    Click(QStringLiteral("undoButton"));
    EXPECT_NEAR(Volume(LastBody()), 6000.0, 1.0e-6);

    // A wrong value changes nothing and says where it is.
    Write("width,wide\n");
    EXPECT_TRUE(QTest::qWaitFor([&]() { return Error().find("sizes.csv was not used") != std::string::npos; }, 5000)) << Error();
    EXPECT_NEAR(Volume(LastBody()), 6000.0, 1.0e-6);
}

TEST_F(DesktopSheetTest, ASheetThatCannotBeUsedIsNotLinked) {
    Write("just text\n");
    ChooseFile(QStringLiteral("linkSheetButton"), sheet);
    EXPECT_NE(Error().find("sizes.csv was not used"), std::string::npos) << Error();
    Write("width,30\n");
    QTest::qWait(700);
    EXPECT_NEAR(Volume(LastBody()), 1000.0, 1.0e-6);
}

TEST_F(DesktopSheetTest, WaitsForAnOpenCommand) {
    ChooseFile(QStringLiteral("linkSheetButton"), sheet);
    Edit(session.ListFeatures().back().name, [&](QDialog& panel) {
        Write("width,44\n");
        QTest::qWait(700);
        EXPECT_EQ(session.GetGlobalParameterValue("width"), 30.0);
        panel.reject();
    });
    EXPECT_TRUE(WidthBecomes(44.0)) << status;
}

TEST_F(DesktopSheetTest, TheDocumentRemembersASheetBesideIt) {
    ChooseFile(QStringLiteral("linkSheetButton"), sheet);
    ChooseFile(QStringLiteral("saveButton"), part);
    ASSERT_TRUE(QFile::exists(part)) << status;
    EXPECT_FALSE(workspace.IsModified());

    // The file has the name of the sheet, but not the folder.
    const auto text = spark3d::document::ReadDocumentText(part.toStdString()).value;
    EXPECT_NE(text.find("sizes.csv"), std::string::npos);
    EXPECT_EQ(text.find(folder.path().toStdString()), std::string::npos);

    Click(QStringLiteral("newButton"));
    Write("width,80\n");
    ASSERT_TRUE(workspace.OpenFile(part)) << status;
    EXPECT_NEAR(Volume(LastBody()), 8000.0, 1.0e-6) << status;
    EXPECT_TRUE(workspace.IsModified());
}

TEST_F(DesktopSheetTest, TheDocumentNamesNoOtherFolder) {
    QTemporaryDir other;
    ChooseFile(QStringLiteral("linkSheetButton"), sheet);
    const QString elsewhere = other.filePath(QStringLiteral("part.spark3d"));
    ChooseFile(QStringLiteral("saveButton"), elsewhere);
    EXPECT_NE(status.find("does not remember its spreadsheet"), std::string::npos) << status;
    const auto text = spark3d::document::ReadDocumentText(elsewhere.toStdString());
    ASSERT_TRUE(text) << text.error;
    EXPECT_EQ(text.value.find("sizes.csv"), std::string::npos);

    // A file from someone else cannot make SPARK3D read outside its folder.
    auto state = session.ExportState();
    for (const QString& place : {QStringLiteral("../") + QFileInfo(folder.path()).fileName() + QStringLiteral("/sizes.csv"), sheet}) {
        state.properties["parameterSheet"] = place.toStdString();
        ASSERT_TRUE(spark3d::document::SaveDocument(state, elsewhere.toStdString()));
        Write("width,90\n");
        ASSERT_TRUE(workspace.OpenFile(elsewhere));
        EXPECT_NEAR(Volume(LastBody()), 3000.0, 1.0e-6) << status;
    }
}

TEST_F(DesktopSheetTest, TheParameterWindowSavesLinksAndUnlinks) {
    const auto button = [](QDialog& dialog, const char* name) { return dialog.findChild<QPushButton*>(QString::fromLatin1(name)); };
    const QString made = folder.filePath(QStringLiteral("made.csv"));
    ClickAndUse(QStringLiteral("parametersButton"), [&](QDialog& dialog) {
        const auto press = [&](const char* name) {
            QTimer::singleShot(0, [&]() { Choose(*qobject_cast<QDialog*>(QApplication::activeModalWidget()), made); });
            button(dialog, name)->click();
        };
        press("saveSheet");
        EXPECT_TRUE(QFile::exists(made)) << status;
        EXPECT_FALSE(button(dialog, "updateSheet")->isVisible());
        press("linkSheet");
        EXPECT_TRUE(button(dialog, "updateSheet")->isVisible()) << status;
        const auto* table = dialog.findChild<QTableWidget*>(QStringLiteral("parameterTable"));
        EXPECT_FALSE(table->item(0, 1)->flags() & Qt::ItemIsEditable);
        button(dialog, "unlinkSheet")->click();
        EXPECT_TRUE(table->item(0, 1)->flags() & Qt::ItemIsEditable);
        dialog.accept();
    });
}

} // namespace

TEST_F(DesktopFeatureTest, AFormIsAddedAndPulledIntoShape) {
    ClickAndAccept(QStringLiteral("formButton"), {{"width", 40}, {"depth", 30}, {"height", 20}});
    ExpectAdded(FeatureType::Freeform, 1);
    const auto body = LastBody();
    const double before = Volume(body);
    EXPECT_GT(before, 8000.0);

    // The selected face is still there in the panel, although the form is being edited.
    double highest = -1.0;
    std::string top;
    for (const auto& face : session.ListFaces(body)) {
        if (face.info.centroid.z > highest) {
            highest = face.info.centroid.z;
            top = face.id;
        }
    }
    Select(top);
    ClickAndUse(QStringLiteral("editFormButton"), [&](QDialog& panel) {
        EXPECT_EQ(panel.findChild<QToolButton*>(QStringLiteral("parts"))->text(), QStringLiteral("1 face of Solid1"));
        Accept(panel, {{"outward", 10}});
    });
    EXPECT_TRUE(Error().empty()) << Error();
    ASSERT_EQ(session.ListFeatures().size(), 1u) << "the form is changed, not added again";
    const double pulled = Volume(body);
    EXPECT_GT(pulled, before + 100.0);

    Edit("Form1", [&](QDialog& panel) {
        Select(session.ListFaces(body).front().id);
        Accept(panel, {{"action", 1}, {"outward", 15}});
    });
    EXPECT_GT(Volume(body), pulled + 100.0);
    EXPECT_TRUE(session.ValidateAll());

    Run("edit.undo");
    EXPECT_NEAR(Volume(body), pulled, 1.0e-6);
    Run("edit.undo");
    EXPECT_NEAR(Volume(body), before, 1.0e-6);
}

TEST_F(DesktopFeatureTest, AFormIsOpenedBridgedAndFilled) {
    ClickAndAccept(QStringLiteral("formButton"), {{"width", 60}, {"depth", 20}, {"height", 20}, {"facesX", 5}, {"facesY", 1}, {"facesZ", 1}});
    const auto body = LastBody();
    const double before = Volume(body);
    const auto middle = [](const auto& info) {
        if constexpr (requires { info.centroid; }) {
            return info.centroid;
        } else {
            return info.midpoint;
        }
    };
    const auto nearest = [&](const auto& list, double x, double z) {
        std::string best;
        double least = 1.0e9;
        for (const auto& item : list) {
            const auto c = middle(item.info);
            const double apart = std::abs(c.x - x) + std::abs(c.z - z);
            if (apart < least) {
                least = apart;
                best = item.id;
            }
        }
        return best;
    };
    const auto act = [&](const QString& action, const std::vector<std::string>& picks) {
        Edit("Form1", [&](QDialog& panel) {
            for (const auto& id : picks) {
                Select(id, id != picks.front());
            }
            const auto* choice = panel.findChild<QComboBox*>(QStringLiteral("action"));
            Accept(panel, {{"action", choice->findText(action)}});
        });
        EXPECT_TRUE(Error().empty()) << Error();
    };
    act(QStringLiteral("Bridge"), {nearest(session.ListFaces(body), -12, 20), nearest(session.ListFaces(body), 12, 20)});
    EXPECT_GT(Volume(body), before + 50.0);
    EXPECT_TRUE(session.ValidateAll());
    Run("edit.undo");
    EXPECT_NEAR(Volume(body), before, 1.0e-6);

    act(QStringLiteral("Delete faces"), {nearest(session.ListFaces(body), 12, 20)});
    ASSERT_NE(session.ListBodies().size(), 0u);
    act(QStringLiteral("Fill hole"), {nearest(session.ListEdges(body), 6, 20)});
    EXPECT_NEAR(Volume(body), before, 0.05 * before) << "the form is closed again";
    EXPECT_TRUE(session.ValidateAll());
}

TEST_F(DesktopFeatureTest, EveryFormToStartFromWorks) {
    for (int type = 0; type < 5; ++type) {
        ClickAndAccept(QStringLiteral("formButton"), {{"type", type}});
        ExpectAdded(FeatureType::Freeform, static_cast<std::size_t>(type) + 1);
    }
    // A ring whose tube is thicker than the ring makes no sense.
    ClickAndAccept(QStringLiteral("formButton"), {{"type", 3}, {"radius", 5}, {"tube", 20}});
    EXPECT_FALSE(Error().empty());
    EXPECT_EQ(session.ListFeatures().size(), 5u);
}

TEST_F(DesktopFeatureTest, SketchesBecomeForms) {
    ClickAndAccept(QStringLiteral("formButton"), {{"type", 5}});
    EXPECT_FALSE(Error().empty()) << "there is no sketch yet";
    AddSketch("Base", Drawing().Rect({0, 0}, {20, 10}));
    ClickAndAccept(QStringLiteral("formButton"), {{"type", 5}, {"length", 15}});
    EXPECT_NEAR(Volume(LastBody()), 20.0 * 10 * 15, 1.0e-3) << Error();

    AddSketch("Ring", Drawing().Circle({40, 0}, 5.0), StandardPlane::XZ);
    ClickAndUse(QStringLiteral("formButton"), [&](QDialog& panel) {
        auto* sketch = panel.findChild<QComboBox*>(QStringLiteral("sketch"));
        sketch->setCurrentIndex(sketch->findText(QStringLiteral("Ring")));
        Accept(panel, {{"type", 6}, {"rows", 12}, {"axis", 0}});
    });
    EXPECT_NEAR(Volume(LastBody()) / (2 * std::numbers::pi * 40 * std::numbers::pi * 25), 1.0, 0.01) << Error();

    AddSketch("Path", Drawing().Chain({{0, 0}, {0, 30}}, false), StandardPlane::XZ);
    AddSketch("Tube", Drawing().Circle({0, 0}, 4.0));
    ClickAndUse(QStringLiteral("formButton"), [&](QDialog& panel) {
        auto* sketch = panel.findChild<QComboBox*>(QStringLiteral("sketch"));
        sketch->setCurrentIndex(sketch->findText(QStringLiteral("Tube")));
        auto* path = panel.findChild<QComboBox*>(QStringLiteral("path"));
        path->setCurrentIndex(path->findText(QStringLiteral("Path")));
        Accept(panel, {{"type", 7}});
    });
    EXPECT_NEAR(Volume(LastBody()) / (std::numbers::pi * 16 * 30), 1.0, 0.02) << Error();

    AddSketch("Top", Drawing().Circle({0, 0}, 8.0), StandardPlane::XY, 40.0);
    ClickAndUse(QStringLiteral("formButton"), [&](QDialog& panel) {
        auto* sections = panel.findChild<QListWidget*>(QStringLiteral("sections"));
        for (int i = 0; i < sections->count(); ++i) {
            const auto name = sections->item(i)->text();
            sections->item(i)->setCheckState(name == QLatin1String("Tube") || name == QLatin1String("Top") ? Qt::Checked : Qt::Unchecked);
        }
        Accept(panel, {{"type", 8}});
    });
    EXPECT_NEAR(Volume(LastBody()) / (std::numbers::pi * 40 * (16 + 32 + 64) / 3), 1.0, 0.02) << Error();
    EXPECT_EQ(session.ListBodies().size(), 4u);
    EXPECT_TRUE(session.ValidateAll());
}

TEST_F(DesktopFeatureTest, FormsKeepTheirSymmetryAndMatchOtherBodies) {
    AddBox(10, 40, 10, {0, 0, 0});
    const auto box = LastBody();
    ClickAndAccept(QStringLiteral("formButton"), {{"type", 4}, {"width", 40}, {"depth", 40}, {"facesX", 4}, {"facesY", 4}});
    const auto body = LastBody();
    const double low = session.ListFeatures().back().cage->points.front().x - 1.0e-3;
    const auto act = [&](const QString& action, const std::vector<std::string>& picks, std::map<QString, double> values, const std::string& target = {}) {
        Edit("Form1", [&](QDialog& panel) {
            auto* choice = panel.findChild<QComboBox*>(QStringLiteral("action"));
            choice->setCurrentIndex(choice->findText(action));
            for (const auto& id : picks) {
                Select(id, id != picks.front());
            }
            if (!target.empty()) {
                panel.findChild<QToolButton*>(QStringLiteral("target"))->click();
                Select(target);
            }
            Accept(panel, values);
        });
    };
    const auto edgesAt = [&](const std::string& of, auto fits) {
        std::vector<std::string> ids;
        for (const auto& e : session.ListEdges(of)) {
            if (fits(e.info)) {
                ids.push_back(e.id);
            }
        }
        return ids;
    };
    act(QStringLiteral("Symmetry"), {}, {{"mirror", 1}});
    EXPECT_TRUE(Error().empty()) << Error();
    ASSERT_TRUE(session.ListFeatures().back().cage->symmetry);
    std::string corner;
    double most = -1e9;
    for (const auto& f : session.ListFaces(body)) {
        if (f.info.centroid.x > most) {
            most = f.info.centroid.x;
            corner = f.id;
        }
    }
    act(QStringLiteral("Move"), {corner}, {{"outward", 10}});
    EXPECT_TRUE(Error().empty()) << Error();
    double left = 0.0;
    double right = 0.0;
    for (const auto& f : session.ListFaces(body)) {
        (f.info.centroid.x < low + 20.0 ? left : right) += f.info.centroid.z;
    }
    EXPECT_GT(std::abs(left), 1.0);
    EXPECT_NEAR(left, right, 1.0e-6) << "the other half moved too";
    act(QStringLiteral("Symmetry"), {}, {{"mirror", 0}});
    EXPECT_FALSE(session.ListFeatures().back().cage->symmetry);

    ASSERT_GT(low, 10.0) << "the form stands beside the box";
    const auto target = edgesAt(box, [](const auto& e) { return std::abs(e.midpoint.x - 10) < 1e-6 && std::abs(e.midpoint.z - 10) < 1e-6; });
    ASSERT_EQ(target.size(), 1u);
    const auto open = edgesAt(body, [&](const auto& e) { return e.start.x < low + 0.1 && e.end.x < low + 0.1; });
    ASSERT_GE(open.size(), 4u);
    act(QStringLiteral("Match an edge"), {open.front()}, {}, target.front());
    EXPECT_TRUE(Error().empty()) << Error();
    EXPECT_GE(edgesAt(body, [](const auto& e) { return std::abs(e.midpoint.x - 10) < 1e-4 && std::abs(e.midpoint.z - 10) < 1e-4; }).size(), 4u);
    EXPECT_LT(spark3d::kernel::KernelAdapter::ComputeBoundingBox(session.GetBodyShape(body).value).value.max.z, 10.05) << "it leaves the box level";
    EXPECT_TRUE(session.ValidateAll());

    act(QStringLiteral("Freeze"), {session.ListFaces(body).front().id}, {});
    EXPECT_TRUE(Error().empty()) << Error();
    act(QStringLiteral("Move"), {session.ListFaces(body).front().id}, {{"outward", 10}});
    EXPECT_NE(Error().find("frozen"), std::string::npos) << Error();
}

TEST_F(DesktopFeatureTest, EditFormNeedsAForm) {
    AddBox(10, 10, 10);
    Click(QStringLiteral("editFormButton"));
    EXPECT_FALSE(Error().empty());
}
