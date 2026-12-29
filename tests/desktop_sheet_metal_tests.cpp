// The panels of the sheet metal commands.
#include "desktop_test_fixture.hpp"
#include "sketch_model_fixture.hpp"

#include "spark3d/document/sheet_metal_body.hpp"
#include "spark3d/document/sheet_metal_style.hpp"
#include "spark3d/viewport/camera_math.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QLineEdit>
#include <QSettings>
#include <QSlider>
#include <QTableWidget>
#include <QTest>
#include <QTreeWidget>

namespace {

using spark3d::document::StandardPlane;
using spark3d::tests::Drawing;
namespace param = spark3d::document::param;

class DesktopSheetMetalTest : public DesktopWorkspaceTest {
protected:
    ~DesktopSheetMetalTest() override {
        QSettings settings(QSettings::IniFormat, QSettings::UserScope, "SPARK3D", "Desktop");
        settings.remove("sheetMetalRules");
        settings.remove("sheetMetalRuleOfNewParts");
        settings.remove("sheetMetalPunches");
    }

    std::string AddSketch(const Drawing& drawing, double offset = 0.0) {
        FeatureNode f;
        f.type = FeatureType::Sketch;
        f.sketch = std::make_shared<const spark3d::document::SketchData>(drawing.Data());
        f.parameters = {{param::kPlane, static_cast<double>(StandardPlane::XY)}, {param::kOffset, offset}};
        const auto result = session.AddFeature(f);
        EXPECT_TRUE(result.ok) << result.error;
        workspace.RefreshFromDocument();
        return result.affectedFeatureIds.at(0);
    }

    std::string FaceNear(const std::string& body, Vec3 at, Vec3 normal) const {
        std::string best;
        double nearest = 1.0e9;
        for (const auto& f : session.ListFaces(body)) {
            const auto& n = f.info.normal;
            const auto& c = f.info.centroid;
            const double d = std::hypot(c.x - at.x, c.y - at.y, c.z - at.z);
            if (n.x * normal.x + n.y * normal.y + n.z * normal.z > 0.99 && d < nearest) {
                nearest = d;
                best = f.id;
            }
        }
        return best;
    }
};

TEST_F(DesktopSheetMetalTest, FaceAndTabComeFromSketches) {
    AddSketch(Drawing().Rect({0, 0}, {80, 40}));
    ClickAndAccept(QStringLiteral("sheetFaceButton"), {{"outline", 1}, {"thickness", 2}});
    ExpectAdded(FeatureType::SheetMetalFace, 2);
    const auto sheet = LastBody();
    EXPECT_NEAR(session.GetBodyVolume(sheet).value, 6400.0, 1.0e-3);
    AddSketch(Drawing().Rect({80, 10}, {100, 30}), 2.0);
    ClickAndAccept(QStringLiteral("sheetFaceButton"), {{"outline", 2}, {"operation", 1}});
    ExpectAdded(FeatureType::SheetMetalFace, 4);
    EXPECT_EQ(session.ListBodies().size(), 1u);
    EXPECT_NEAR(session.GetBodyVolume(sheet).value, 7200.0, 1.0e-3);
}

TEST_F(DesktopSheetMetalTest, NewSheetsFollowTheRuleOfThePart) {
    namespace doc = spark3d::document;
    const auto choose = [](QDialog& panel, const char* name, const QString& text) {
        auto* box = panel.findChild<QComboBox*>(QString::fromLatin1(name));
        ASSERT_NE(box, nullptr) << name;
        const int index = box->findText(text);
        ASSERT_GE(index, 0) << name;
        box->setCurrentIndex(index);
        emit box->activated(index);
    };
    ClickAndUse(QStringLiteral("sheetDefaultsButton"), [&](QDialog& panel) {
        choose(panel, "rule", QStringLiteral("Aluminum"));
        EXPECT_EQ(panel.findChild<QComboBox*>(QStringLiteral("material"))->currentText(), QStringLiteral("Aluminum 5754"));
        auto* thickness = panel.findChild<QDoubleSpinBox*>(QStringLiteral("thickness"));
        thickness->setValue(3.0);
        EXPECT_NEAR(panel.findChild<QDoubleSpinBox*>(QStringLiteral("bendRadius"))->value(), 3.0, 1.0e-9);
        EXPECT_NEAR(panel.findChild<QDoubleSpinBox*>(QStringLiteral("reliefDepth"))->value(), 4.5, 1.0e-9);
        panel.findChild<QLineEdit*>(QStringLiteral("name"))->setText(QStringLiteral("Bracket plate"));
        panel.findChild<QPushButton*>(QStringLiteral("saveRule"))->click();
        panel.findChild<QCheckBox*>(QStringLiteral("newParts"))->setChecked(true);
        panel.accept();
    });
    const auto style = doc::SheetMetalStyleOf(session);
    ASSERT_TRUE(style);
    EXPECT_EQ(style->name, "Bracket plate");
    EXPECT_EQ(style->values.at(doc::kSheetBendRadius), doc::CommonSheetMetalStyles().at(3).values.at(doc::kSheetBendRadius));
    EXPECT_EQ(workspace.findChild<QComboBox*>(QStringLiteral("materialChoice"))->currentText(), QStringLiteral("Aluminum 5754"));

    AddSketch(Drawing().Rect({0, 0}, {80, 40}));
    ClickAndAccept(QStringLiteral("sheetFaceButton"));
    ExpectAdded(FeatureType::SheetMetalFace, 2);
    const auto sheet = LastBody();
    EXPECT_NEAR(session.GetBodyVolume(sheet).value, 80 * 40 * 3, 1.0e-3);
    EXPECT_TRUE(doc::FollowsSheetMetalStyle(session.ListFeatures(), sheet));

    // The rule changes, and the sheet with it.
    ClickAndUse(QStringLiteral("sheetDefaultsButton"), [&](QDialog& panel) {
        EXPECT_EQ(panel.findChild<QComboBox*>(QStringLiteral("rule"))->currentText(), QStringLiteral("Bracket plate (in this part)"));
        EXPECT_TRUE(panel.findChild<QCheckBox*>(QStringLiteral("newParts"))->isChecked());
        panel.findChild<QDoubleSpinBox*>(QStringLiteral("thickness"))->setValue(1.0);
        panel.accept();
    });
    EXPECT_NEAR(session.GetBodyVolume(sheet).value, 80 * 40, 1.0e-3);

    // Another part starts with it.
    ASSERT_TRUE(session.LoadState({}).ok);
    workspace.RefreshFromDocument();
    ASSERT_FALSE(doc::SheetMetalStyleOf(session));
    AddSketch(Drawing().Rect({0, 0}, {80, 40}));
    ClickAndAccept(QStringLiteral("sheetFaceButton"));
    ASSERT_TRUE(doc::SheetMetalStyleOf(session));
    EXPECT_NEAR(session.GetBodyVolume(LastBody()).value, 80 * 40, 1.0e-3);

    ClickAndUse(QStringLiteral("sheetDefaultsButton"), [&](QDialog& panel) {
        choose(panel, "rule", QStringLiteral("Bracket plate (own)"));
        auto* remove = panel.findChild<QPushButton*>(QStringLiteral("removeRule"));
        EXPECT_FALSE(remove->isHidden());
        remove->click();
        EXPECT_LT(panel.findChild<QComboBox*>(QStringLiteral("rule"))->findText(QStringLiteral("Bracket plate (own)")), 0);
        panel.reject();
    });
}

TEST_F(DesktopSheetMetalTest, CommandsAskForTheSketchThatTheyNeed) {
    Click(QStringLiteral("sheetFaceButton"));
    EXPECT_NE(status.find("click a flat face or a plane"), std::string::npos) << status;
    // A sketch of another kind, or one that is used, does not count.
    AddSketch(Drawing().Chain({{0, 30}, {0, 0}, {60, 0}}, false));
    status.clear();
    Click(QStringLiteral("sheetFaceButton"));
    EXPECT_NE(status.find("click a flat face or a plane"), std::string::npos) << status;
    ClickAndAccept(QStringLiteral("sheetContourButton"));
    ExpectAdded(FeatureType::SheetMetalContour, 2);
    for (const char* button : {"sheetContourButton", "sheetRollButton", "sheetFoldButton", "sheetRipButton", "sheetPunchButton",
                               "sheetLoftButton"}) {
        status.clear();
        Click(QString::fromLatin1(button));
        EXPECT_NE(status.find("click a flat face or a plane"), std::string::npos) << button << status;
        EXPECT_EQ(OpenDialog(), nullptr) << button;
    }
    AddSketch(Drawing().Rect({0, 0}, {80, 40}));
    ClickAndUse(QStringLiteral("sheetFaceButton"), [](QDialog& panel) {
        EXPECT_EQ(panel.findChild<QComboBox*>(QStringLiteral("outline"))->currentIndex(), 2);
        panel.reject();
    });
}

TEST_F(DesktopSheetMetalTest, RadiusFollowsTheThicknessInThePanel) {
    namespace doc = spark3d::document;
    const auto number = [](QDialog& panel, const char* name) { return panel.findChild<QDoubleSpinBox*>(QString::fromLatin1(name)); };
    // No rule in the part
    AddSketch(Drawing().Rect({0, 0}, {80, 40}));
    ClickAndUse(QStringLiteral("sheetFaceButton"), [&](QDialog& panel) {
        number(panel, "thickness")->setValue(3);
        EXPECT_NEAR(number(panel, "bendRadius")->value(), 3, 1.0e-9);
        EXPECT_NEAR(number(panel, "kFactor")->value(), 0.44, 1.0e-9);
        panel.accept();
    });
    const auto sheet = session.ListFeatures().back().id;
    EXPECT_NEAR(session.GetFeature(sheet)->parameters.at(param::kBendRadius), 3, 1.0e-9);
    const auto edit = [&](const std::function<void(QDialog&)>& use) {
        bool saw = false;
        QTimer::singleShot(0, [&]() {
            if (auto* dialog = OpenDialog()) {
                saw = true;
                use(*dialog);
            }
        });
        auto* row = Row(session.GetFeature(sheet)->name);
        ASSERT_NE(row, nullptr);
        emit workspace.findChild<QTreeWidget*>(QStringLiteral("modelBrowser"))->itemDoubleClicked(row, 0);
        QApplication::processEvents();
        EXPECT_TRUE(saw);
    };
    edit([&](QDialog& panel) {
        number(panel, "thickness")->setValue(4);
        EXPECT_NEAR(number(panel, "bendRadius")->value(), 4, 1.0e-9);
        number(panel, "bendRadius")->setValue(7);
        number(panel, "thickness")->setValue(5);
        EXPECT_NEAR(number(panel, "bendRadius")->value(), 7, 1.0e-9) << "the user typed this one";
        panel.accept();
    });
    edit([&](QDialog& panel) {
        number(panel, "thickness")->setValue(2);
        EXPECT_NEAR(number(panel, "bendRadius")->value(), 7, 1.0e-9);
        panel.accept();
    });

    // With a rule, a typed thickness takes the radius along, and the K-factor stays with the rule.
    ASSERT_TRUE(doc::UseSheetMetalStyle(session, doc::CommonSheetMetalStyles().at(3), true).ok);
    edit([&](QDialog& panel) {
        EXPECT_NEAR(number(panel, "bendRadius")->value(), 2, 1.0e-9);
        number(panel, "thickness")->setValue(8);
        EXPECT_NEAR(number(panel, "bendRadius")->value(), 16, 1.0e-9);
        panel.accept();
    });
    const auto f = *session.GetFeature(sheet);
    EXPECT_FALSE(f.formulas.contains(param::kThickness));
    EXPECT_FALSE(f.formulas.contains(param::kBendRadius));
    EXPECT_EQ(f.formulas.at(param::kKFactor), doc::kSheetKFactor);
    // The same number as the rule has is still a number.
    ASSERT_TRUE(doc::UseSheetMetalStyle(session, doc::CommonSheetMetalStyles().at(3), true).ok);
    edit([&](QDialog& panel) {
        auto* thickness = number(panel, "thickness");
        for (const char* typed : {"3", "2"}) {
            thickness->selectAll();
            QTest::keyClicks(thickness, QString::fromLatin1(typed));
        }
        EXPECT_NEAR(number(panel, "bendRadius")->value(), 2, 1.0e-9);
        panel.accept();
    });
    EXPECT_FALSE(session.GetFeature(sheet)->formulas.contains(param::kThickness));
    EXPECT_FALSE(session.GetFeature(sheet)->formulas.contains(param::kBendRadius));
}

TEST_F(DesktopSheetMetalTest, FlangesAreMeasuredAsChosenAndHaveArrows) {
    const auto sheet = AddSheet(50, 100);
    auto* view = new spark3d::viewport::ViewportWidget;
    workspace.AttachViewport(view);
    workspace.resize(1200, 800);
    workspace.show();
    Select(EdgeAt(sheet, {100, 25, 2}));
    ClickAndUse(QStringLiteral("sheetFlangeButton"), [&](QDialog& panel) {
        const auto choice = [&](const char* name) { return panel.findChild<QComboBox*>(QString::fromLatin1(name)); };
        const auto number = [&](const char* name) { return panel.findChild<QDoubleSpinBox*>(QString::fromLatin1(name)); };
        const auto* upright = panel.findChild<QCheckBox*>(QStringLiteral("upright"));
        const auto handle = [&](const char* id) {
            const auto handles = view->Handles();
            const auto at = std::find_if(handles.begin(), handles.end(), [&](const auto& h) { return h.id == id; });
            return at == handles.end() ? std::optional<spark3d::viewport::Handle>() : std::optional(*at);
        };
        EXPECT_TRUE(upright->isHidden()) << "both ways are the same at a right angle";
        number("length")->setValue(25);
        ASSERT_TRUE(handle("length").has_value());
        // The arrow ends where the wall does, and starts at the outer side of the sheet.
        EXPECT_NEAR(handle("length")->Place().z, 25, 1.0e-6);
        EXPECT_NEAR(handle("length")->origin.z, 0, 1.0e-6);
        choice("heightFrom")->setCurrentIndex(1);
        EXPECT_NEAR(handle("length")->origin.z, 2, 1.0e-6);
        choice("heightFrom")->setCurrentIndex(2);
        EXPECT_NEAR(handle("length")->origin.z, 4, 1.0e-6);
        ASSERT_TRUE(handle("angle").has_value());
        EXPECT_NEAR(std::abs(handle("angle")->direction.y), 1, 1.0e-6);
        EXPECT_FALSE(handle("startOffset").has_value());
        choice("extent")->setCurrentIndex(2);
        ASSERT_TRUE(handle("startOffset").has_value());
        ASSERT_TRUE(handle("endOffset").has_value());
        EXPECT_NEAR(std::abs(handle("startOffset")->origin.y - handle("endOffset")->origin.y), 50, 1.0e-6);
        number("angle")->setValue(60);
        EXPECT_FALSE(upright->isHidden());
        choice("heightExtent")->setCurrentIndex(1);
        EXPECT_TRUE(number("length")->isHidden());
        choice("heightExtent")->setCurrentIndex(0);
        choice("extent")->setCurrentIndex(0);
        number("angle")->setValue(90);
        panel.accept();
    });
    ExpectAdded(FeatureType::SheetMetalFlange, 2);
    EXPECT_NEAR(session.GetBodyBoundingBox(sheet).value.max.z, 29, 1.0e-3);
    EXPECT_TRUE(view->Handles().empty());
}

TEST_F(DesktopSheetMetalTest, ContourFlangeFoldAndRipUseSketches) {
    AddSketch(Drawing().Chain({{0, 30}, {0, 0}, {100, 0}}, false));
    ClickAndAccept(QStringLiteral("sheetContourButton"), {{"width", 40}});
    ExpectAdded(FeatureType::SheetMetalContour, 2);
    ASSERT_TRUE(session.Undo().ok);

    AddSheet(50, 100);
    const auto sheet = LastBody();
    AddSketch(Drawing().Chain({{20, 0}, {20, 10}}, false), 2.0);
    Select(Face(sheet, up));
    ClickAndAccept(QStringLiteral("sheetRipButton"), {{"sketch", 1}, {"gap", 1}});
    ExpectAdded(FeatureType::SheetMetalRip, 4);
    AddSketch(Drawing().Chain({{60, 0}, {60, 50}}, false), 2.0);
    Select(Face(sheet, up));
    ClickAndAccept(QStringLiteral("sheetFoldButton"), {{"sketch", 2}, {"angle", 60}});
    ExpectAdded(FeatureType::SheetMetalFold, 6);
}

TEST_F(DesktopSheetMetalTest, BendAsksForTwoEdges) {
    const auto first = AddSheet(50, 100);
    AddSketch(Drawing().Rect({140, 0}, {200, 50}), 20.0);
    ClickAndAccept(QStringLiteral("sheetFaceButton"));
    const auto second = LastBody();
    Select(EdgeAt(first, {100, 25, 2}));
    ClickAndUse(QStringLiteral("sheetJoinButton"), [&](QDialog& panel) {
        Select(EdgeAt(second, {0, 25, 0}));
        const auto* relief = panel.findChild<QDoubleSpinBox*>(QStringLiteral("reliefWidth"));
        ASSERT_NE(relief, nullptr);
        EXPECT_FALSE(relief->isHidden());
        panel.accept();
    });
    EXPECT_EQ(session.ListFeatures().back().type, FeatureType::SheetMetalJoin) << status;
    EXPECT_EQ(session.ListBodies().size(), 1u);
}

TEST_F(DesktopSheetMetalTest, CutUsesTheSketchOnTheSheet) {
    const auto sheet = AddSheet(50, 100);
    Select(EdgeAt(sheet, {100, 25, 2}));
    ClickAndAccept(QStringLiteral("sheetFlangeButton"), {{"length", 30}});
    Click(QStringLiteral("sheetCutButton"));
    EXPECT_NE(status.find("click a flat face or a plane"), std::string::npos) << status;
    AddSketch(Drawing().Rect({80, 15}, {115, 35}), 2.0);
    Select(FaceNear(sheet, {50, 25, 2}, {0, 0, 1}));
    const double before = session.GetBodyVolume(sheet).value;
    ClickAndUse(QStringLiteral("sheetCutButton"), [](QDialog& panel) {
        auto* across = panel.findChild<QCheckBox*>(QStringLiteral("acrossBends"));
        const auto* depth = panel.findChild<QDoubleSpinBox*>(QStringLiteral("depth"));
        ASSERT_NE(across, nullptr);
        EXPECT_TRUE(depth->isHidden());
        panel.findChild<QComboBox*>(QStringLiteral("extent"))->setCurrentIndex(1);
        EXPECT_FALSE(depth->isHidden());
        EXPECT_TRUE(across->isHidden());
        panel.findChild<QComboBox*>(QStringLiteral("extent"))->setCurrentIndex(0);
        across->setChecked(true);
        panel.accept();
    });
    EXPECT_EQ(session.ListFeatures().back().type, FeatureType::SheetMetalCut) << status;
    EXPECT_NEAR(before - session.GetBodyVolume(sheet).value, 35 * 20 * 2, 80);
}

TEST_F(DesktopSheetMetalTest, ConvertAndCornerWorkOnTheSelection) {
    const auto box = AddBox(80, 60, 30);
    Select(Face(box, Vec3{0, 0, -1}));
    ClickAndAccept(QStringLiteral("sheetConvertButton"), {{"thickness", 1}, {"bendRadius", 1}});
    ExpectAdded(FeatureType::SheetMetalConvert, 2);
    Select(box);
    ClickAndUse(QStringLiteral("flatPatternButton"), [](QDialog& window) {
        const auto* table = window.findChild<QTableWidget*>(QStringLiteral("bendTable"));
        ASSERT_NE(table, nullptr);
        EXPECT_EQ(table->rowCount(), 5);
        window.reject();
    });

    AddSheet(50, 100);
    const auto sheet = LastBody();
    const auto [x, y, z] = session.ListFeatures().back().origin;
    for (const Vec3 at : {Vec3{100, 25, 2}, Vec3{50, 0, 2}}) {
        Select(EdgeAt(sheet, at));
        ClickAndAccept(QStringLiteral("sheetFlangeButton"), {{"length", 25}});
    }
    Select(FaceNear(sheet, {x + 103, y, z + 14}, {0, -1, 0}));
    Select(FaceNear(sheet, {x + 100, y - 3, z + 14}, {1, 0, 0}), true);
    ClickAndAccept(QStringLiteral("sheetCornerButton"), {{"kind", 1}});
    ExpectAdded(FeatureType::SheetMetalCorner, 6);
}

TEST_F(DesktopSheetMetalTest, FlatPatternUnfoldsTheModelInTheView) {
    AddSheet(50, 100);
    const auto sheet = LastBody();
    Select(EdgeAt(sheet, {100, 25, 2}));
    ClickAndAccept(QStringLiteral("sheetFlangeButton"), {{"length", 30}});
    auto* view = new spark3d::viewport::ViewportWidget;
    workspace.AttachViewport(view);
    workspace.resize(1200, 800);
    workspace.show();
    view->SyncDocument(session);
    const auto before = view->CaptureCameraState();
    const auto content = session.ContentId();
    const auto until = [](const std::function<bool()>& reached) { return QTest::qWaitFor(reached, 10000); };

    Select(sheet);
    ClickAndUse(QStringLiteral("flatPatternButton"), [&](QDialog& panel) {
        auto* slider = panel.findChild<QSlider*>(QStringLiteral("unfolded"));
        ASSERT_NE(slider, nullptr);
        EXPECT_TRUE(view->HasStandIn());
        EXPECT_EQ(slider->value(), 0);
        // It lies there flat until the user goes back, seen from above.
        EXPECT_TRUE(until([&]() {
            const auto seen = spark3d::viewport::DirectionToCamera(view->CaptureCameraState());
            return slider->value() == slider->maximum() && !view->IsTurning() && std::abs(seen.z) > 1.0 - 1.0e-6;
        }));
        auto* table = panel.findChild<QTableWidget*>(QStringLiteral("bendTable"));
        table->setCurrentCell(0, 0);
        EXPECT_TRUE(panel.findChild<QLabel*>(QStringLiteral("bendDetails"))->text().contains(QStringLiteral("4.524")));
        slider->setValue(300);
        EXPECT_TRUE(view->HasStandIn());
        panel.findChild<QPushButton*>(QStringLiteral("okButton"))->click();
        EXPECT_TRUE(until([&]() { return !panel.isVisible(); }));
        EXPECT_EQ(slider->value(), 0);
    });
    EXPECT_FALSE(view->HasStandIn());
    EXPECT_TRUE(until([&]() { return !view->IsTurning(); }));
    EXPECT_EQ(view->CaptureCameraState(), before);
    EXPECT_EQ(session.ContentId(), content);

    // Esc and other commands go back at once, also in the middle of the movement.
    ClickAndUse(QStringLiteral("flatPatternButton"), [](QDialog& panel) { panel.reject(); });
    EXPECT_FALSE(view->HasStandIn());
}

TEST_F(DesktopSheetMetalTest, TheFlatSheetHasATabOfItsOwn) {
    AddSheet(50, 100);
    const auto sheet = LastBody();
    Select(EdgeAt(sheet, {100, 25, 2}));
    ClickAndAccept(QStringLiteral("sheetFlangeButton"), {{"length", 30}, {"bendRadius", 1}});
    auto* ribbon = workspace.findChild<QTabWidget*>(QStringLiteral("InventorRibbon"));
    const auto button = [&](const char* name) { return workspace.findChild<QToolButton*>(QString::fromLatin1(name)); };
    int flat = 0;
    while (flat < ribbon->count() && ribbon->tabText(flat) != QStringLiteral("Flat Pattern")) {
        ++flat;
    }
    ASSERT_LT(flat, ribbon->count());
    EXPECT_FALSE(ribbon->isTabVisible(flat));
    EXPECT_FALSE(button("flatDxfButton")->isEnabled());
    const int before = ribbon->currentIndex();
    workspace.show();

    QByteArray table;
    Select(sheet);
    ClickAndUse(QStringLiteral("flatPatternButton"), [&](QDialog& panel) {
        EXPECT_TRUE(ribbon->isTabVisible(flat));
        EXPECT_EQ(ribbon->currentIndex(), flat);
        button("flatCheckButton")->click();
        EXPECT_TRUE(panel.isVisible()); // The commands of the tab leave the sheet flat.
        const auto labels = panel.findChildren<QLabel*>();
        EXPECT_TRUE(std::any_of(labels.begin(), labels.end(), [](const QLabel* label) { return label->text().contains(QStringLiteral("can crack")); }));
        table = Export(QStringLiteral("flatBendTableButton"), QStringLiteral("bends.csv"));
        EXPECT_TRUE(panel.isVisible());
        button("flatFoldBackButton")->click();
        EXPECT_TRUE(QTest::qWaitFor([&]() { return !panel.isVisible(); }, 10000));
    });
    EXPECT_FALSE(ribbon->isTabVisible(flat));
    EXPECT_EQ(ribbon->currentIndex(), before);
    EXPECT_FALSE(button("flatDxfButton")->isEnabled());
    const auto lines = QString::fromUtf8(table).trimmed().split(QStringLiteral("\r\n"));
    ASSERT_EQ(lines.size(), 2);
    EXPECT_TRUE(lines[0].contains(QStringLiteral("Radius (mm)"))) << lines[0].toStdString();
    EXPECT_TRUE(lines[1].contains(QStringLiteral(",90.00,"))) << lines[1].toStdString();
}

TEST_F(DesktopSheetMetalTest, PunchUnfoldAndRefoldTakeTheirInputs) {
    AddSketch(Drawing().Chain({{0, 30}, {0, 0}, {60, 0}}, false));
    ClickAndAccept(QStringLiteral("sheetContourButton"), {{"width", 40}});
    const auto sheet = LastBody();
    Select(FaceNear(sheet, {30, 2, 20}, {0, 1, 0}));
    ClickAndAccept(QStringLiteral("sheetUnfoldButton"));
    ExpectAdded(FeatureType::SheetMetalUnfold, 3);
    Select(sheet);
    ClickAndAccept(QStringLiteral("sheetRefoldButton"));
    ExpectAdded(FeatureType::SheetMetalRefold, 4);

    AddSheet(50, 100);
    const auto plate = LastBody();
    const auto [x, y, z] = session.ListFeatures().back().origin;
    Drawing points;
    points.Point({x + 30, y + 25});
    AddSketch(points, 2.0);
    Select(Face(plate, up));
    ClickAndAccept(QStringLiteral("sheetPunchButton"), {{"kind", 2}, {"length", 20}, {"width", 8}});
    ExpectAdded(FeatureType::SheetMetalPunch, 7);
}

TEST_F(DesktopSheetMetalTest, OwnPunchesAreKept) {
    AddSheet(50, 100);
    const auto plate = LastBody();
    const auto [x, y, z] = session.ListFeatures().back().origin;
    AddSketch(Drawing().Chain({{0, 0}, {12, 0}, {0, 6}}, true), 40.0);
    AddSketch(Drawing().Mark({x + 30, y + 25}), 2.0);
    const double before = session.GetBodyVolume(plate).value;
    Select(Face(plate, up));
    ClickAndUse(QStringLiteral("sheetPunchButton"), [](QDialog& panel) {
        panel.findChild<QComboBox*>(QStringLiteral("kind"))->setCurrentIndex(4);
        auto* punch = panel.findChild<QComboBox*>(QStringLiteral("punch"));
        ASSERT_EQ(punch->count(), 1);
        auto* keep = panel.findChild<QPushButton*>(QStringLiteral("keepPunch"));
        EXPECT_FALSE(keep->isEnabled());
        panel.findChild<QLineEdit*>(QStringLiteral("punchName"))->setText(QStringLiteral("Wedge"));
        ASSERT_TRUE(keep->isEnabled());
        keep->click();
        EXPECT_EQ(punch->count(), 2);
        EXPECT_EQ(punch->currentText(), QStringLiteral("Wedge"));
        EXPECT_TRUE(keep->isHidden());
        panel.accept();
    });
    ExpectAdded(FeatureType::SheetMetalPunch, 4);
    EXPECT_NEAR(session.GetBodyVolume(plate).value, before - 36 * 2, 1.0e-3);

    // It is there in another part, until the user takes it off the list.
    ASSERT_TRUE(session.LoadState({}).ok);
    workspace.RefreshFromDocument();
    AddSheet(50, 100);
    const auto next = LastBody();
    const auto origin = session.ListFeatures().back().origin;
    AddSketch(Drawing().Mark({origin.x + 30, origin.y + 25}), 2.0);
    Select(Face(next, up));
    ClickAndUse(QStringLiteral("sheetPunchButton"), [](QDialog& panel) {
        panel.findChild<QComboBox*>(QStringLiteral("kind"))->setCurrentIndex(4);
        auto* punch = panel.findChild<QComboBox*>(QStringLiteral("punch"));
        EXPECT_EQ(punch->currentText(), QStringLiteral("Wedge"));
        panel.findChild<QPushButton*>(QStringLiteral("removePunch"))->click();
        EXPECT_EQ(punch->count(), 0);
        panel.reject();
    });
}

TEST_F(DesktopSheetMetalTest, FlatPatternShowsFormingLinesAndAFlatDrawing) {
    AddSheet(50, 100);
    const auto plate = LastBody();
    const auto [x, y, z] = session.ListFeatures().back().origin;
    Select(Face(plate, up));
    ClickAndAccept(QStringLiteral("sheetSideButton"));
    ExpectAdded(FeatureType::SheetMetalSide, 2);
    AddSketch(Drawing().Chain({{x + 40, y + 5}, {x + 40, y + 45}}, false), 2.0);
    Select(Face(plate, up));
    ClickAndAccept(QStringLiteral("sheetMarkButton"), {{"angle", 45}, {"bendRadius", 3}});
    ExpectAdded(FeatureType::SheetMetalMark, 4);
    Select(plate);
    ClickAndUse(QStringLiteral("flatPatternButton"), [](QDialog& panel) {
        auto* table = panel.findChild<QTableWidget*>(QStringLiteral("bendTable"));
        ASSERT_EQ(table->rowCount(), 1);
        EXPECT_EQ(table->item(0, 2)->text(), QStringLiteral("45.0°"));
        auto* drawing = panel.findChild<QWidget*>(QStringLiteral("flatDrawing"));
        ASSERT_NE(drawing, nullptr);
        drawing->resize(120 * 2 + 16, 136); // 100 mm lie along the width.
        for (int at = 0; at < drawing->width() && table->currentRow() < 0; at += 4) {
            QTest::mouseClick(drawing, Qt::LeftButton, {}, QPoint(at, drawing->height() / 2));
        }
        EXPECT_EQ(table->currentRow(), 0);
        EXPECT_TRUE(panel.findChild<QLabel*>(QStringLiteral("bendDetails"))->text().contains(QStringLiteral("forming")));
        panel.reject();
    });
}

TEST_F(DesktopSheetMetalTest, LoftTakesTwoOpenSketches) {
    AddSketch(Drawing().Chain({{0, 40}, {0, 0}, {80, 0}, {80, 40}}, false));
    AddSketch(Drawing().Rect({200, 0}, {220, 20})); // Closed, so it is not the partner of an open one
    AddSketch(Drawing().Chain({{15, 40}, {15, 10}, {65, 10}, {65, 40}}, false), 60.0);
    ClickAndUse(QStringLiteral("sheetLoftButton"), [](QDialog& panel) {
        EXPECT_NE(panel.findChild<QComboBox*>(QStringLiteral("sketch"))->currentData(),
                  panel.findChild<QComboBox*>(QStringLiteral("secondSketch"))->currentData());
        EXPECT_TRUE(panel.findChild<QWidget*>(QStringLiteral("gap"))->isHidden());
        panel.accept();
    });
    ExpectAdded(FeatureType::SheetMetalLoft, 4);
    const auto flat = spark3d::document::FlatPatternOf(session, LastBody());
    ASSERT_TRUE(flat.ok) << flat.error;
    EXPECT_EQ(flat.value.bends.size(), 2u);
}

TEST_F(DesktopSheetMetalTest, RollAndLoftUseSketches) {
    AddSketch(Drawing().Chain({{20, 0}, {20, 30}}, false));
    ClickAndAccept(QStringLiteral("sheetRollButton"), {{"angle", 270}});
    ExpectAdded(FeatureType::SheetMetalRoll, 2);
    AddSketch(Drawing().Rect({-40, -30}, {40, 30}));
    AddSketch(Drawing().Circle({0, 0}, 20), 50.0);
    ClickAndAccept(QStringLiteral("sheetLoftButton"), {{"thickness", 1}, {"bendRadius", 1}, {"facets", 4}});
    ExpectAdded(FeatureType::SheetMetalLoft, 5);
}

} // namespace
