// The panels of Slot, Grill, Rule Fillet, Sculpt, Copy Object, Bend Part, Unwrap, Mark and Finish.
#include "desktop_test_fixture.hpp"
#include "sketch_model_fixture.hpp"
#include "spark3d/document/decals.hpp"
#include "spark3d/document/finishes.hpp"

#include <QImage>
#include <QLineEdit>
#include <QListWidget>
#include <QTemporaryDir>
#include <QToolButton>

#include <cmath>

namespace {

using spark3d::document::StandardPlane;
using spark3d::tests::Drawing;
namespace document = spark3d::document;
namespace param = spark3d::document::param;

class DesktopPartCommandTest : public DesktopWorkspaceTest {
protected:
    DesktopPartCommandTest() {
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
    std::string AddSketch(const std::string& name, const Drawing& drawing, double offset = 0.0) {
        FeatureNode f;
        f.type = FeatureType::Sketch;
        f.name = name;
        f.sketch = std::make_shared<const document::SketchData>(drawing.Data());
        f.parameters = {{param::kPlane, static_cast<double>(StandardPlane::XY)}, {param::kOffset, offset}};
        return Add(f);
    }
    /// A surface along the lines of a sketch.
    std::string AddWall(const Drawing& drawing, double from, double height) {
        FeatureNode f;
        f.type = FeatureType::ExtrudeSketch;
        f.referenceFeatureId = AddSketch("Wall", drawing, from);
        f.parameters = {{param::kDistance, height}, {param::kSurface, 1.0}};
        return session.GetFeature(Add(f))->outputBodyId;
    }
    /// Opens the panel of the newest feature. `use` has to close it.
    void EditLast(const std::function<void(QDialog&)>& use) {
        bool sawPanel = false;
        QTimer::singleShot(0, [&]() {
            if (auto* panel = OpenDialog()) {
                sawPanel = true;
                use(*panel);
            }
        });
        auto* row = Row(session.ListFeatures().back().name);
        ASSERT_NE(row, nullptr);
        emit workspace.findChild<QTreeWidget*>(QStringLiteral("modelBrowser"))->itemDoubleClicked(row, 0);
        QApplication::processEvents();
        EXPECT_TRUE(sawPanel) << status;
    }
    static void Choose(QDialog& panel, const char* name, int index) {
        auto* choice = panel.findChild<QComboBox*>(QString::fromLatin1(name));
        ASSERT_NE(choice, nullptr) << name;
        choice->setCurrentIndex(index);
    }
    static bool Shows(QDialog& panel, const char* name) {
        const auto* input = panel.findChild<QWidget*>(QString::fromLatin1(name));
        return input && !input->isHidden();
    }
    static int CheckedIn(QDialog& panel, const char* name) {
        const auto* list = panel.findChild<QListWidget*>(QString::fromLatin1(name));
        int count = 0;
        for (int i = 0; list && i < list->count(); ++i) {
            count += list->item(i)->checkState() == Qt::Checked ? 1 : 0;
        }
        return count;
    }
    /// The parameters of the newest feature stay the same when its panel is opened and accepted.
    void ExpectPanelKeepsIt() {
        const auto before = session.ListFeatures().back();
        EditLast([&](QDialog& panel) { Accept(panel); });
        const auto after = session.ListFeatures().back();
        EXPECT_EQ(before.parameters, after.parameters);
        EXPECT_EQ(before.referenceFeatureIds, after.referenceFeatureIds);
        EXPECT_EQ(before.targetFaceIds, after.targetFaceIds);
        EXPECT_EQ(before.toolBodyIds, after.toolBodyIds);
    }

    const Vec3 up{0.0, 0.0, 1.0};
};

double SlotArea(double length, double width) {
    return length * width + kPi * width * width / 4.0;
}

TEST_F(DesktopPartCommandTest, SlotGoesOnAFaceOrAlongASketch) {
    const auto box = AddBox(60, 40, 10);
    Select(Face(box, up));
    ClickAndUse(QStringLiteral("cutSlotButton"), [&](QDialog& panel) {
        EXPECT_FALSE(Shows(panel, "headWidth"));
        Choose(panel, "kind", 2);
        EXPECT_TRUE(Shows(panel, "headWidth"));
        Accept(panel, {{"length", 20}, {"width", 6}, {"depth", 6}, {"headWidth", 10}, {"headDepth", 2}});
    });
    ExpectAdded(FeatureType::Slot, 2);
    EXPECT_NEAR(Volume(box), 24000.0 - 4.0 * SlotArea(20, 6) - 2.0 * SlotArea(20, 10), 1.0e-3);
    ExpectPanelKeepsIt();
    session.Undo();
    workspace.RefreshFromDocument();

    AddSketch("Path", Drawing().Chain({{10, 10}, {40, 10}}, false), 10.0);
    ClickAndUse(QStringLiteral("cutSlotButton"), [&](QDialog& panel) {
        EXPECT_EQ(panel.findChild<QComboBox*>(QStringLiteral("place"))->currentIndex(), 1);
        EXPECT_FALSE(Shows(panel, "length"));
        Accept(panel, {{"width", 4}, {"extent", 1}});
    });
    ExpectAdded(FeatureType::Slot, 3);
    EXPECT_FALSE(session.ListFeatures().back().parameters.contains(param::kLength));
    ExpectPanelKeepsIt();
}

TEST_F(DesktopPartCommandTest, GrillTakesItsSketches) {
    const auto box = AddBox(60, 60, 4);
    AddSketch("Border", Drawing().Rect({10, 10}, {50, 50}), 4.0);
    AddSketch("Ribs", Drawing().Chain({{30, 5}, {30, 55}}, false), 4.0);
    AddSketch("Spars", Drawing().Chain({{5, 30}, {55, 30}}, false), 4.0);
    const auto corner = session.GetBodyBoundingBox(box).value.min;
    ASSERT_NEAR(corner.x, 0.0, 1.0e-6);
    ClickAndUse(QStringLiteral("grillButton"), [&](QDialog& panel) {
        EXPECT_EQ(CheckedIn(panel, "ribs"), 1);
        EXPECT_EQ(CheckedIn(panel, "spars"), 1);
        EXPECT_EQ(CheckedIn(panel, "islands"), 0);
        Accept(panel, {{"thickness", 2}, {"sparThickness", 4}});
    });
    ExpectAdded(FeatureType::Grill, 5);
    EXPECT_NEAR(Volume(box), 14400.0 - 6400.0 + 4.0 * (80.0 + 160.0 - 8.0), 1.0e-3);
    ExpectPanelKeepsIt();
}

TEST_F(DesktopPartCommandTest, RuleFilletRoundsWhatFits) {
    const auto box = AddBox(40, 40, 10);
    ClickAndUse(QStringLiteral("ruleFilletButton"), [&](QDialog& panel) {
        EXPECT_FALSE(Shows(panel, "features"));
        Accept(panel, {{"radius", 2}, {"along", 3}});
    });
    ExpectAdded(FeatureType::RuleFillet, 2);
    EXPECT_NEAR(Volume(box), 16000.0 - 4.0 * (1.0 - kPi / 4.0) * 4.0 * 10.0, 1.0e-3);
    ExpectPanelKeepsIt();
    session.Undo();
    workspace.RefreshFromDocument();
    Select(Face(box, up));
    ClickAndUse(QStringLiteral("ruleFilletButton"), [&](QDialog& panel) {
        EXPECT_EQ(panel.findChild<QComboBox*>(QStringLiteral("rule"))->currentIndex(), 1);
        Accept(panel, {{"radius", 1}});
    });
    ExpectAdded(FeatureType::RuleFillet, 2);
    EXPECT_EQ(session.ListFeatures().back().targetFaceIds.size(), 1U);
}

TEST_F(DesktopPartCommandTest, SculptFillsAndCuts) {
    AddWall(Drawing().Rect({200, 0}, {220, 20}), 0, 30);
    for (const double at : {5.0, 15.0}) {
        FeatureNode plane;
        plane.type = FeatureType::WorkPlane;
        plane.name = "Lid";
        plane.parameters = {{param::kPlane, 2.0}, {param::kOffset, at}};
        Add(plane);
    }
    ClickAndUse(QStringLiteral("sculptButton"), [&](QDialog& panel) {
        auto* planes = panel.findChild<QListWidget*>(QStringLiteral("planes"));
        ASSERT_EQ(planes->count(), 2);
        planes->item(0)->setCheckState(Qt::Checked);
        planes->item(1)->setCheckState(Qt::Checked);
        Accept(panel);
    });
    EXPECT_EQ(session.ListFeatures().back().type, FeatureType::Sculpt) << status;
    EXPECT_NEAR(Volume(LastBody()), 4000.0, 1.0e-3);
    ExpectPanelKeepsIt();
}

TEST_F(DesktopPartCommandTest, OneSurfaceCutsABody) {
    const auto box = AddBox(40, 40, 20);
    AddWall(Drawing().Chain({{10, -10}, {10, 50}}, false), -5, 40);
    ClickAndUse(QStringLiteral("sculptButton"), [&](QDialog& panel) {
        EXPECT_EQ(panel.findChild<QComboBox*>(QStringLiteral("operation"))->currentIndex(), 2);
        Accept(panel);
    });
    EXPECT_EQ(session.ListFeatures().back().type, FeatureType::Sculpt) << status;
    const double volume = Volume(box);
    EXPECT_TRUE(std::abs(volume - 8000.0) < 1.0e-3 || std::abs(volume - 24000.0) < 1.0e-3) << volume;
    ExpectPanelKeepsIt();
}

TEST_F(DesktopPartCommandTest, CopyObjectTakesABodyOrFaces) {
    const auto box = AddBox(20, 20, 10);
    ClickAndAccept(QStringLiteral("copyObjectButton"));
    ExpectAdded(FeatureType::CopyObject, 2);
    EXPECT_NEAR(Volume(LastBody()), 4000.0, 1.0e-6);
    Select(Face(box, up));
    ClickAndUse(QStringLiteral("copyObjectButton"), [&](QDialog& panel) {
        EXPECT_EQ(panel.findChild<QComboBox*>(QStringLiteral("what"))->currentIndex(), 1);
        EXPECT_FALSE(Shows(panel, "surface"));
        Accept(panel);
    });
    ExpectAdded(FeatureType::CopyObject, 3);
    EXPECT_EQ(session.ListFaces(LastBody()).size(), 1U);
    ExpectPanelKeepsIt();
}

TEST_F(DesktopPartCommandTest, BendPartFollowsALine) {
    const auto box = AddBox(100, 20, 4);
    AddSketch("Line", Drawing().Chain({{50, 0}, {50, 20}}, false), 4.0);
    ClickAndUse(QStringLiteral("bendPartButton"), [&](QDialog& panel) {
        EXPECT_FALSE(Shows(panel, "arcLength"));
        Accept(panel, {{"radius", 20}, {"angle", 90}});
    });
    ExpectAdded(FeatureType::BendPart, 3);
    EXPECT_GT(session.GetBodyBoundingBox(box).value.max.z, 30.0);
    ExpectPanelKeepsIt();
    EditLast([&](QDialog& panel) {
        Choose(panel, "method", 1);
        EXPECT_TRUE(Shows(panel, "arcLength"));
        EXPECT_FALSE(Shows(panel, "angle"));
        Accept(panel, {{"arcLength", 10.0 * kPi}});
    });
    EXPECT_FALSE(session.ListFeatures().back().parameters.contains(param::kAngleDeg));
}

TEST_F(DesktopPartCommandTest, UnwrapAndMarkTakeFaces) {
    const auto rod = AddCylinder();
    Select(RoundFace(rod));
    ClickAndAccept(QStringLiteral("unwrapButton"));
    ExpectAdded(FeatureType::Unwrap, 2);
    double round = 0.0;
    for (const auto& face : session.ListFaces(rod)) {
        round = std::max(round, face.info.area);
    }
    EXPECT_NEAR(session.ListFaces(LastBody()).at(0).info.area, round, 0.01 * round);
    ExpectPanelKeepsIt();
}

TEST_F(DesktopPartCommandTest, MarkDividesAFace) {
    const auto box = AddBox(40, 40, 10);
    AddSketch("Ring", Drawing().Circle({20, 20}, 5), 10.0);
    Select(Face(box, up));
    ClickAndAccept(QStringLiteral("markButton"));
    ExpectAdded(FeatureType::Mark, 3);
    EXPECT_EQ(session.ListFaces(box).size(), 7U);
    ExpectPanelKeepsIt();
}

TEST_F(DesktopPartCommandTest, FinishKeepsItsTextAndColor) {
    const auto box = AddBox(40, 40, 10);
    Select(Face(box, up));
    ClickAndUse(QStringLiteral("finishButton"), [&](QDialog& panel) {
        panel.findChild<QLineEdit*>(QStringLiteral("text"))->setText(QStringLiteral("RAL 5015"));
        Accept(panel, {{"kind", 3}, {"thickness", 0.02}});
    });
    ExpectAdded(FeatureType::Finish, 2);
    const auto all = document::FinishesOf(session);
    ASSERT_EQ(all.size(), 1U);
    EXPECT_EQ(all[0].text, "RAL 5015");
    EXPECT_EQ(all[0].kind, document::FinishKind::Plating);
    EXPECT_EQ(all[0].color, document::UsualColor(document::FinishKind::Plating));
    EXPECT_NEAR(all[0].area, 1600.0, 1.0e-6);
    ExpectPanelKeepsIt();
    EditLast([&](QDialog& panel) {
        panel.findChild<QLineEdit*>(QStringLiteral("text"))->setText(QStringLiteral("Zinc"));
        Accept(panel, {{"what", 0}});
    });
    EXPECT_EQ(document::FinishesOf(session).at(0).faces.size(), 6U);
    EXPECT_EQ(document::FinishesOf(session).at(0).text, "Zinc");
}

TEST_F(DesktopPartCommandTest, DecalPutsAPictureOnAFace) {
    const auto box = AddBox(40, 40, 10);
    const QTemporaryDir place;
    const QString file = place.filePath(QStringLiteral("logo.png"));
    QImage picture(40, 20, QImage::Format_RGBA8888);
    picture.fill(QColor(200, 30, 30, 128));
    picture.setText(QStringLiteral("Author"), QStringLiteral("someone"));
    ASSERT_TRUE(picture.save(file));

    Select(Face(box, up));
    std::size_t previewed = 0;
    QTimer::singleShot(0, [&]() {
        auto* panel = OpenDialog();
        ASSERT_NE(panel, nullptr);
        for (const auto& look : workspace.BodyLooks()) {
            previewed += look.decals.size();
        }
        EXPECT_NEAR(panel->findChild<QDoubleSpinBox*>(QStringLiteral("width"))->value(), 24.0, 1.0e-9) << "Most of the face";
        Accept(*panel, {{"offsetU", 5.0}, {"opacity", 50.0}});
    });
    EXPECT_TRUE(workspace.AddDecal(file)) << status;
    EXPECT_EQ(previewed, 1U) << "The view shows it while the panel is open";
    ExpectAdded(FeatureType::Decal, 2);
    const auto all = document::DecalsOf(session);
    ASSERT_EQ(all.size(), 1U);
    EXPECT_EQ(all[0].picture->name, "logo.png");
    EXPECT_EQ(all[0].picture->data.find("someone"), std::string::npos) << "What the file says about its author stays out";
    EXPECT_DOUBLE_EQ(all[0].opacity, 0.5);
    EXPECT_NEAR(all[0].place.height, 12.0, 1.0e-9);
    ASSERT_EQ(workspace.BodyLooks().size(), 1U);
    ASSERT_EQ(workspace.BodyLooks()[0].decals.size(), 1U);
    EXPECT_EQ(workspace.BodyLooks()[0].decals[0].image->width, 40);
    EXPECT_NEAR(workspace.BodyLooks()[0].decals[0].place.middle.x - all[0].place.middle.x, 0.0, 1.0e-12);
    ExpectPanelKeepsIt();

    // A cancelled change leaves the picture where it was.
    EditLast([&](QDialog& panel) {
        panel.findChild<QDoubleSpinBox*>(QStringLiteral("width"))->setValue(10.0);
        EXPECT_NEAR(workspace.BodyLooks().at(0).decals.at(0).place.width, 10.0, 1.0e-9);
        panel.reject();
    });
    EXPECT_NEAR(workspace.BodyLooks().at(0).decals.at(0).place.width, 24.0, 1.0e-9);

    EXPECT_FALSE(workspace.AddDecal(place.filePath(QStringLiteral("missing.png"))));
}

TEST_F(DesktopPartCommandTest, FilletHasEdgeSetsAllEdgesAndFullRounds) {
    const auto box = AddBox(40, 10, 20);
    const auto upright = [&](double x, double y) {
        for (const auto& edge : session.ListEdges(box)) {
            const auto& at = edge.info.midpoint;
            if (std::abs(at.x - x) + std::abs(at.y - y) + std::abs(at.z - 10.0) < 1.0e-6) {
                return edge.id;
            }
        }
        ADD_FAILURE() << "no such edge";
        return std::string();
    };
    const double corner = 1.0 - kPi / 4.0;
    Select(upright(0, 0));
    ClickAndUse(QStringLiteral("filletButton"), [&](QDialog& panel) {
        EXPECT_FALSE(Shows(panel, "edges2"));
        EXPECT_FALSE(Shows(panel, "firstSide"));
        panel.findChild<QCheckBox*>(QStringLiteral("set2"))->setChecked(true);
        EXPECT_TRUE(Shows(panel, "set3"));
        EXPECT_FALSE(Shows(panel, "smooth")) << "that has one radius";
        Select(upright(40, 0));
        Accept(panel, {{"radius", 2}, {"setRadius2", 3}});
    });
    ExpectAdded(FeatureType::Fillet, 2);
    EXPECT_NEAR(Volume(box), 8000.0 - 20.0 * corner * (4.0 + 9.0), 1.0e-3);
    ExpectPanelKeepsIt();
    session.Undo();
    workspace.RefreshFromDocument();

    ClickAndUse(QStringLiteral("filletButton"), [&](QDialog& panel) {
        panel.findChild<QCheckBox*>(QStringLiteral("allRounds"))->setChecked(true);
        Accept(panel, {{"radius", 1}}); // The only body needs no click.
    });
    ExpectAdded(FeatureType::Fillet, 2);
    EXPECT_EQ(session.ListFaces(box).size(), 26u) << "6 faces, 12 edges and 8 corners";
    ExpectPanelKeepsIt();
    session.Undo();
    workspace.RefreshFromDocument();

    ClickAndUse(QStringLiteral("filletButton"), [&](QDialog& panel) {
        Choose(panel, "filletKind", 1);
        EXPECT_FALSE(Shows(panel, "radius"));
        Select(Face(box, {0, -1, 0}));
        Select(Face(box, up));
        Select(Face(box, {0, 1, 0}));
        Accept(panel);
    });
    ExpectAdded(FeatureType::Fillet, 2);
    EXPECT_NEAR(Volume(box), 40.0 * (10.0 * 15.0 + kPi * 12.5), 1.0e-3);
    EXPECT_FALSE(session.ListFeatures().back().parameters.contains(param::kRadius));
    ExpectPanelKeepsIt();
    EditLast([&](QDialog& panel) {
        Choose(panel, "filletKind", 0);
        Select(upright(0, 0));
        Accept(panel, {{"radius", 2}, {"smooth", 1}});
    });
    const auto now = session.ListFeatures().back();
    EXPECT_TRUE(now.targetFaceIds.empty());
    EXPECT_FALSE(now.parameters.contains(param::kMiddleFaces));
    EXPECT_EQ(now.parameters.at(param::kSmooth), 1.0);
}

TEST_F(DesktopPartCommandTest, LoftGoesFromFaceToFace) {
    const auto block = [&](const char* name, Drawing drawing, double from) {
        FeatureNode f;
        f.type = FeatureType::ExtrudeSketch;
        f.referenceFeatureId = AddSketch(name, drawing, from);
        f.parameters = {{param::kDistance, 10.0}};
        return session.GetFeature(Add(f))->outputBodyId;
    };
    const auto lower = block("Lower", Drawing().Rect({0, 0}, {20, 20}), 0.0);
    const auto upper = block("Upper", Drawing().Rect({0, 0}, {20, 20}), 40.0);
    ClickAndUse(QStringLiteral("loftButton"), [&](QDialog& panel) {
        panel.findChild<QToolButton*>(QStringLiteral("startFace"))->click();
        Select(Face(lower, up));
        panel.findChild<QToolButton*>(QStringLiteral("endFace"))->click();
        Select(Face(upper, {0, 0, -1}));
        EXPECT_EQ(panel.findChild<QComboBox*>(QStringLiteral("startCondition"))->currentIndex(), 1);
        Accept(panel, {{"endWeight", 2}});
    });
    ExpectAdded(FeatureType::LoftSketch, 5);
    const auto made = session.ListFeatures().back();
    EXPECT_TRUE(made.referenceFeatureIds.empty());
    EXPECT_EQ(made.parameters.at(param::kStartWeight), 1.0);
    EXPECT_EQ(made.parameters.at(param::kEndWeight), 2.0);
    EXPECT_NEAR(Volume(made.outputBodyId), 12000.0, 1.0e-3);
    ExpectPanelKeepsIt();
}

} // namespace
