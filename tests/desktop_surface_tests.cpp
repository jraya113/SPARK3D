// The panels of the surface commands.
#include "desktop_test_fixture.hpp"
#include "sketch_model_fixture.hpp"
#include "spark3d/document/imported_body.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <QListWidget>

#include <cmath>

namespace {

using spark3d::document::StandardPlane;
using spark3d::tests::Drawing;
namespace param = spark3d::document::param;

class DesktopSurfaceTest : public DesktopWorkspaceTest {
protected:
    /// Adds a sketch and makes it the one that the next command offers, as if it was just drawn.
    std::string AddSketch(const Drawing& drawing, StandardPlane plane = StandardPlane::XY, double offset = 0.0) {
        FeatureNode f;
        f.type = FeatureType::Sketch;
        f.sketch = std::make_shared<const spark3d::document::SketchData>(drawing.Data());
        f.parameters = {{param::kPlane, static_cast<double>(plane)}, {param::kOffset, offset}};
        const auto result = session.AddFeature(f);
        EXPECT_TRUE(result.ok) << result.error;
        workspace.RefreshFromDocument();
        return result.affectedFeatureIds.at(0);
    }
    /// A flat surface over the ground: X from -width to 0, Y from 0 to length.
    std::string AddPlate(double width, double length) {
        AddSketch(Drawing().Chain({{0, 0}, {width, 0}}, false), StandardPlane::XZ);
        ClickAndAccept(QStringLiteral("extrudeButton"), {{"distance", length}});
        EXPECT_TRUE(Error().empty()) << Error();
        return LastBody();
    }
    static QString Facts(const QDialog& panel) { return panel.findChild<QLabel*>(QStringLiteral("facts"))->text(); }
    double Area(const std::string& body) const {
        return KernelAdapter::ComputeSurfaceArea(session.GetBodyShape(body).value).value;
    }
    bool IsSolid(const std::string& body) const { return session.ValidateBody(body).solidCount > 0; }
};

TEST_F(DesktopSurfaceTest, AnOpenSketchBecomesASurface) {
    AddSketch(Drawing().Chain({{10, 0}, {10, 30}, {25, 30}}, false));
    ClickAndUse(QStringLiteral("extrudeButton"), [&](QDialog& panel) {
        const auto* result = panel.findChild<QComboBox*>(QStringLiteral("operation"));
        EXPECT_EQ(result->currentIndex(), result->count() - 1) << "open lines can only make a surface";
        EXPECT_TRUE(panel.findChild<QDoubleSpinBox*>(QStringLiteral("taper"))->isHidden());
        Accept(panel, {{"distance", 20}, {"side", 2}});
    });
    ExpectAdded(FeatureType::ExtrudeSketch, 2);
    EXPECT_NEAR(Area(LastBody()), 900.0, 1.0e-3);
    AddSketch(Drawing().Chain({{10, 0}, {10, 30}, {25, 30}}, false));
    ClickAndAccept(QStringLiteral("revolveButton"));
    ExpectAdded(FeatureType::RevolveSketch, 4);
    EXPECT_FALSE(IsSolid(LastBody()));

    AddSketch(Drawing().Rect({100, 0}, {120, 20}));
    ClickAndUse(QStringLiteral("extrudeButton"), [&](QDialog& panel) {
        auto* result = panel.findChild<QComboBox*>(QStringLiteral("operation"));
        EXPECT_EQ(result->currentIndex(), 0) << "a closed sketch still makes a solid";
        Accept(panel, {{"distance", 10}, {"operation", result->count() - 1.0}});
    });
    ExpectAdded(FeatureType::ExtrudeSketch, 6);
    EXPECT_NEAR(Area(LastBody()), 800.0, 1.0e-3) << "a tube without ends";
}

TEST_F(DesktopSurfaceTest, OpenSketchesCanBeLofted) {
    AddSketch(Drawing().Chain({{0, 0}, {40, 0}}, false));
    AddSketch(Drawing().Chain({{0, 0}, {40, 0}}, false), StandardPlane::XY, 30);
    ClickAndAccept(QStringLiteral("loftButton"));
    ExpectAdded(FeatureType::LoftSketch, 3);
    EXPECT_NEAR(Area(LastBody()), 1200.0, 1.0e-2);
}

TEST_F(DesktopSurfaceTest, ASurfaceIsExtendedTrimmedAndThickened) {
    const auto plate = AddPlate(50, 30);
    EXPECT_NEAR(Area(plate), 1500.0, 1.0e-3);
    Select(EdgeAt(plate, {0, 15, 0}));
    ClickAndAccept(QStringLiteral("extendButton"), {{"distance", 10}});
    ExpectAdded(FeatureType::ExtendEdges, 3);
    EXPECT_NEAR(Area(plate), 1800.0, 1.0e-3);

    AddSketch(Drawing().Circle({-20, 15}, 5));
    ClickAndAccept(QStringLiteral("trimButton"), {{"plane", 4}, {"flipped", 1}}); // After the planes and the first sketch
    ExpectAdded(FeatureType::TrimSurface, 5);
    EXPECT_NEAR(Area(plate), 25 * kPi, 1.0e-3) << "the part inside the circle";
    ASSERT_TRUE(session.Undo().ok);
    workspace.RefreshFromDocument();
    ClickAndAccept(QStringLiteral("trimButton"), {{"plane", 4}});
    ExpectAdded(FeatureType::TrimSurface, 5);
    EXPECT_NEAR(Area(plate), 1800.0 - 25 * kPi, 1.0e-3);

    Select(plate); // The whole surface
    ClickAndAccept(QStringLiteral("thickenButton"), {{"thickness", 2}, {"symmetric", 1}});
    ExpectAdded(FeatureType::ThickenFace, 6);
    EXPECT_NEAR(Volume(LastBody()), 2 * (1800.0 - 25 * kPi), 0.01);
}

TEST_F(DesktopSurfaceTest, ABodyCutsASurface) {
    const auto plate = AddPlate(50, 30);
    AddBox(20, 60, 20, {-30, -10, -10});
    Select(plate);
    ClickAndAccept(QStringLiteral("trimButton"), {{"flipped", 1}});
    ExpectAdded(FeatureType::TrimSurface, 4);
    EXPECT_NEAR(Area(plate), 600.0, 1.0e-3) << "what lies inside the box";
}

TEST_F(DesktopSurfaceTest, FacesAndEdgesOfASolidGiveSurfaces) {
    const auto box = AddBox(40, 30, 20);
    Select(Face(box, up));
    Select(Face(box, {1, 0, 0}), true);
    ClickAndAccept(QStringLiteral("offsetSurfaceButton"), {{"distance", 0}});
    ExpectAdded(FeatureType::OffsetSurface, 2);
    EXPECT_NEAR(Area(LastBody()), 1200.0 + 600.0, 1.0e-3);

    Select(EdgeAt(box, {20, 0, 20}));
    ClickAndUse(QStringLiteral("ruledSurfaceButton"), [&](QDialog& panel) {
        EXPECT_TRUE(panel.findChild<QComboBox*>(QStringLiteral("axis"))->isHidden());
        Accept(panel, {{"kind", 2}, {"axis", 2}, {"length", 10}});
    });
    ExpectAdded(FeatureType::RuledSurface, 3);
    EXPECT_NEAR(Area(LastBody()), 400.0, 1.0e-3);

    Select(EdgeAt(box, {20, 0, 20}));
    for (const Vec3& middle : {Vec3{20, 30, 20}, Vec3{0, 15, 20}, Vec3{40, 15, 20}}) {
        Select(EdgeAt(box, middle), true);
    }
    ClickAndAccept(QStringLiteral("patchButton"));
    ExpectAdded(FeatureType::BoundaryPatch, 4);
    EXPECT_NEAR(Area(LastBody()), 1200.0, 1.0e-3);
}

TEST_F(DesktopSurfaceTest, AFaceTakesTheShapeOfASurface) {
    const auto box = AddBox(40, 30, 20, {0, 0, 0});
    AddSketch(Drawing().Chain({{10, 25}, {-20, 35}, {-50, 25}}, false), StandardPlane::XZ, -10);
    ClickAndAccept(QStringLiteral("extrudeButton"), {{"distance", 60}});
    ExpectAdded(FeatureType::ExtrudeSketch, 3);
    Select(Face(box, up));
    ClickAndAccept(QStringLiteral("replaceFaceButton")); // The only surface is chosen already.
    ExpectAdded(FeatureType::ReplaceFace, 4);
    EXPECT_NEAR(Volume(box), 40 * 30 * (25 + 10.0 / 3 + 35) / 2, 0.01);
}

TEST_F(DesktopSurfaceTest, SurfaceFeaturesCanBeEdited) {
    const auto plate = AddPlate(50, 30);
    QTimer::singleShot(0, [&]() {
        auto* panel = OpenDialog();
        ASSERT_NE(panel, nullptr);
        const auto* result = panel->findChild<QComboBox*>(QStringLiteral("operation"));
        EXPECT_EQ(result->currentIndex(), result->count() - 1);
        Accept(*panel, {{"distance", 40}});
    });
    auto* row = Row("Extrusion1");
    ASSERT_NE(row, nullptr);
    emit row->treeWidget()->itemDoubleClicked(row, 0);
    EXPECT_NEAR(Area(plate), 2000.0, 1.0e-3) << Error();
    EXPECT_FALSE(IsSolid(plate));
}

TEST_F(DesktopSurfaceTest, EdgesAreBlendedAndMatched) {
    const auto low = AddPlate(30, 40); // X from -30 to 0
    AddSketch(Drawing().Chain({{-20, 20}, {-50, 20}}, false), StandardPlane::XZ);
    ClickAndAccept(QStringLiteral("extrudeButton"), {{"distance", 40}});
    const auto high = LastBody();
    ASSERT_NEAR(session.GetBodyBoundingBox(high).value.min.x, 20.0, 1.0e-3);
    // EdgeAt counts from the lowest corner of each body.
    Select(EdgeAt(low, {30, 20, 0}));
    Select(EdgeAt(high, {0, 20, 0}), true);
    ClickAndUse(QStringLiteral("blendSurfaceButton"), [&](QDialog& panel) {
        EXPECT_FALSE(panel.findChild<QDoubleSpinBox*>(QStringLiteral("tension"))->isHidden());
        panel.findChild<QComboBox*>(QStringLiteral("smoothness"))->setCurrentIndex(0);
        EXPECT_TRUE(panel.findChild<QDoubleSpinBox*>(QStringLiteral("tension"))->isHidden());
        Accept(panel, {{"smoothness2", 0}});
    });
    ExpectAdded(FeatureType::BlendSurface, 5);
    EXPECT_NEAR(Area(LastBody()), 40.0 * std::hypot(20.0, 20.0), 1.0e-3);

    Select(EdgeAt(high, {0, 20, 0}));
    Select(EdgeAt(low, {30, 20, 0}), true);
    ClickAndAccept(QStringLiteral("matchSurfaceButton"), {{"smoothness", 2}});
    ExpectAdded(FeatureType::MatchSurface, 6);
    EXPECT_NEAR(session.GetBodyBoundingBox(high).value.min.x, 0.0, 0.01);
}

TEST_F(DesktopSurfaceTest, LooseFacesAreHealedToASolid) {
    AddBox(40, 30, 20);
    const auto box = LastBody();
    const auto cube = session.GetBodyShape(box).value;
    std::vector<FeatureNode> sides;
    for (const auto& face : KernelAdapter::EnumerateFaces(cube)) {
        const auto side = KernelAdapter::GetFaceSubShape(cube, face.index).value;
        const Vec3 apart{face.normal.x * 0.02, face.normal.y * 0.02, face.normal.z * 0.02};
        sides.push_back(spark3d::document::MakeImportedBody("Side", spark3d::kernel::TranslateShape(side, apart).value).value);
    }
    ASSERT_TRUE(session.LoadState({}).ok);
    for (const auto& side : sides) {
        ASSERT_TRUE(session.AddFeature(side).ok);
    }
    workspace.RefreshFromDocument();
    ASSERT_EQ(session.ListBodies().size(), 6U);
    ClickAndUse(QStringLiteral("validateButton"), [&](QDialog& panel) {
        EXPECT_TRUE(Facts(panel).contains("Open edges: 24")) << Facts(panel).toStdString();
        panel.accept();
    });
    ClickAndUse(QStringLiteral("healButton"), [&](QDialog& panel) {
        EXPECT_TRUE(Facts(panel).contains("Open edges now: 24")) << Facts(panel).toStdString();
        Accept(panel, {{"gap", 0.1}});
    });
    ASSERT_EQ(session.ListBodies().size(), 1U);
    EXPECT_EQ(session.ListFeatures().back().type, FeatureType::HealSurfaces);
    EXPECT_EQ(session.ValidateBody(LastBody()).solidCount, 1);
    EXPECT_NE(status.find("solid"), std::string::npos) << status;
    ClickAndUse(QStringLiteral("validateButton"), [&](QDialog& panel) {
        EXPECT_TRUE(Facts(panel).contains("No faults")) << Facts(panel).toStdString();
        panel.accept();
    });
}

TEST_F(DesktopSurfaceTest, AFaceIsBentByItsPoints) {
    const auto plate = AddPlate(60, 40);
    const auto choose = [](QDialog& panel, const QStringList& names) {
        auto* list = panel.findChild<QListWidget*>(QStringLiteral("points"));
        list->clearSelection();
        for (const auto& name : names) {
            const auto items = list->findItems(name, Qt::MatchStartsWith);
            ASSERT_EQ(items.size(), 1) << name.toStdString();
            items.front()->setSelected(true);
        }
    };
    const auto number = [](QDialog& panel, const char* name) { return panel.findChild<QDoubleSpinBox*>(QString::fromLatin1(name)); };
    Select(Face(plate, up));
    ClickAndUse(QStringLiteral("controlPointsButton"), [&](QDialog& panel) {
        EXPECT_EQ(panel.findChild<QListWidget*>(QStringLiteral("points"))->count(), 16) << "the border stays in place";
        EXPECT_TRUE(number(panel, "outward")->isHidden());
        choose(panel, {QStringLiteral("Row 3, column 3")});
        EXPECT_FALSE(number(panel, "outward")->isHidden());
        number(panel, "outward")->setValue(8);
        EXPECT_FALSE(number(panel, "pointsAcross")->isEnabled()) << "another net would lose the moves";
        panel.findChild<QPushButton*>(QStringLiteral("putBack"))->click();
        EXPECT_TRUE(number(panel, "pointsAcross")->isEnabled());
        EXPECT_NEAR(number(panel, "outward")->value(), 0.0, 1.0e-9);
        panel.findChild<QPushButton*>(QStringLiteral("wholeRows"))->click();
        EXPECT_EQ(panel.findChild<QListWidget*>(QStringLiteral("points"))->selectedItems().size(), 4);
        Accept(panel, {{"way", 1}, {"z", 6}});
    });
    ExpectAdded(FeatureType::ControlPoints, 3);
    const auto moves = session.ListFeatures().back().pointMoves;
    ASSERT_EQ(moves.size(), 4u);
    for (const auto& move : moves) {
        EXPECT_EQ(move.row, 2);
        EXPECT_NEAR(move.offset.z, 6.0, 1.0e-6);
    }
    const double before = session.GetBodyBoundingBox(plate).value.max.z;
    EXPECT_GT(before, 1.0);

    QTimer::singleShot(0, [&]() {
        auto* panel = OpenDialog();
        ASSERT_NE(panel, nullptr);
        choose(*panel, {QStringLiteral("Row 3, column 3")});
        EXPECT_NEAR(number(*panel, "outward")->value(), 6.0, 0.001) << "the points are where they were left";
        Accept(*panel, {{"outward", 15}});
    });
    auto* row = Row("Control Points1");
    ASSERT_NE(row, nullptr);
    emit row->treeWidget()->itemDoubleClicked(row, 0);
    EXPECT_GT(session.GetBodyBoundingBox(plate).value.max.z, before + 1.0) << Error();
}

TEST_F(DesktopSurfaceTest, ASurfaceIsRestoredTakenApartAndTurned) {
    const auto plate = AddPlate(50, 30);
    AddSketch(Drawing().Circle({-20, 15}, 5));
    ClickAndAccept(QStringLiteral("trimButton"), {{"plane", 4}, {"flipped", 1}});
    if (Area(plate) < 100.0) { // The sketch cut out the disk
        ClickAndUse(QStringLiteral("untrimButton"), [&](QDialog& panel) {
            panel.findChild<QCheckBox*>(QStringLiteral("outline"))->setChecked(true);
            Accept(panel, {});
        });
        EXPECT_NEAR(Area(plate), 100.0, 1.0e-3) << "the square around it";
    } else {
        ClickAndAccept(QStringLiteral("untrimButton"));
        EXPECT_NEAR(Area(plate), 1500.0, 1.0e-3);
    }
    ExpectAdded(FeatureType::Untrim, 5);
    const double front = session.ListFaces(plate).front().info.normal.z;
    ClickAndUse(QStringLiteral("reverseNormalButton"), [&](QDialog& panel) {
        EXPECT_FALSE(panel.findChild<QLabel*>(QStringLiteral("front"))->isHidden());
        Accept(panel, {});
    });
    ExpectAdded(FeatureType::ReverseNormal, 6);
    EXPECT_NEAR(session.ListFaces(plate).front().info.normal.z, -front, 1.0e-9);

    const auto box = AddBox(40, 30, 20);
    Select(Face(box, {0, 0, 1}));
    ClickAndAccept(QStringLiteral("unstitchButton"));
    ExpectAdded(FeatureType::Unstitch, 8);
    EXPECT_FALSE(IsSolid(box));
    EXPECT_NEAR(Area(box), 5200.0 - 1200.0, 1.0e-3);
    EXPECT_NEAR(Area(LastBody()), 1200.0, 1.0e-3);
}

TEST_F(DesktopSurfaceTest, CombsAndReflectionsOnlyShow) {
    AddSketch(Drawing().Circle({0, 0}, 20));
    ClickAndUse(QStringLiteral("combButton"), [&](QDialog& panel) {
        const auto* facts = panel.findChild<QLabel*>(QStringLiteral("facts"));
        EXPECT_TRUE(facts->text().contains("20 mm")) << facts->text().toStdString();
        EXPECT_GT(panel.findChild<QDoubleSpinBox*>(QStringLiteral("longest"))->value(), 5.0);
        panel.findChild<QComboBox*>(QStringLiteral("sketch"))->setCurrentIndex(0);
        EXPECT_TRUE(facts->text().contains("Select edges")) << facts->text().toStdString();
        panel.accept();
    });
    const auto box = AddBox(40, 30, 20);
    Select(EdgeAt(box, {20, 0, 0}));
    ClickAndUse(QStringLiteral("combButton"), [&](QDialog& panel) {
        const auto* facts = panel.findChild<QLabel*>(QStringLiteral("facts"));
        EXPECT_TRUE(facts->text().contains("Straight")) << facts->text().toStdString();
        panel.reject();
    });
    ClickAndAccept(QStringLiteral("reflectionButton"), {{"around", 1}, {"turn", 40}});
    EXPECT_EQ(session.ListFeatures().size(), 2U);
}

} // namespace
