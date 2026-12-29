// The panels for features of 3D-printed parts.
#include "desktop_test_fixture.hpp"
#include "sketch_model_fixture.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>

namespace {

namespace param = spark3d::document::param;
using spark3d::tests::Drawing;

class DesktopPrintFeatureTest : public DesktopWorkspaceTest {
protected:
    void AddSketch(const Drawing& drawing, double offset) {
        FeatureNode f;
        f.type = FeatureType::Sketch;
        f.sketch = std::make_shared<const spark3d::document::SketchData>(drawing.Data());
        f.parameters = {{param::kPlane, static_cast<double>(spark3d::document::StandardPlane::XY)}, {param::kOffset, offset}};
        ASSERT_TRUE(session.AddFeature(f).ok);
        workspace.RefreshFromDocument();
    }
    static bool IsHidden(const QDialog& panel, const char* name) { return panel.findChild<QWidget*>(QString::fromLatin1(name))->isHidden(); }
    static QComboBox* Kind(const QDialog& panel) { return panel.findChild<QComboBox*>(QStringLiteral("kind")); }
    static constexpr Vec3 kUp{0, 0, 1};
};

TEST_F(DesktopPrintFeatureTest, AHoleGetsARoofByAClickOnTheBodyOrItsWall) {
    const auto body = AddBox(40, 30, 20);
    FeatureNode rod;
    rod.type = FeatureType::Cylinder;
    rod.origin = {-10, 15, 10};
    rod.direction = {1, 0, 0};
    rod.parameters = {{param::kRadius, 4}, {param::kHeight, 60}};
    const auto pin = session.AddFeature(rod);
    ASSERT_TRUE(pin.ok) << pin.error;
    FeatureNode cut;
    cut.type = FeatureType::CombineBodies;
    cut.targetBodyId = body;
    cut.toolBodyIds = {pin.affectedBodyIds.at(0)};
    cut.booleanOp = spark3d::kernel::BooleanOp::Cut;
    ASSERT_TRUE(session.AddFeature(cut).ok);
    workspace.RefreshFromDocument();
    const double before = Volume(body);
    ClickAndAccept(QStringLiteral("teardropButton"));
    ExpectAdded(FeatureType::Teardrop, 4);
    EXPECT_TRUE(session.ListFeatures().back().targetFaceIds.empty());
    EXPECT_LT(Volume(body), before - 10);
    ASSERT_TRUE(session.Undo().ok);
    workspace.RefreshFromDocument();

    Select(RoundFace(body));
    ClickAndUse(QStringLiteral("teardropButton"), [&](QDialog& panel) {
        EXPECT_TRUE(IsHidden(panel, "smallest"));
        Accept(panel, {{"kind", 1}});
    });
    ExpectAdded(FeatureType::Teardrop, 4);
    EXPECT_EQ(session.ListFeatures().back().targetFaceIds.size(), 1U);
}

TEST_F(DesktopPrintFeatureTest, LighteningAndKnurlStartWithTheSelectedFace) {
    const auto plate = AddBox(100, 60, 5);
    Select(Face(plate, kUp));
    ClickAndAccept(QStringLiteral("lighteningButton"), {{"kind", 2}, {"width", 15}});
    ExpectAdded(FeatureType::Lightening, 2);
    EXPECT_LT(Volume(plate), 25000);

    const auto knob = AddCylinder();
    const double before = Volume(knob);
    Select(RoundFace(knob));
    ClickAndUse(QStringLiteral("knurlButton"), [&](QDialog& panel) {
        EXPECT_FALSE(IsHidden(panel, "angle"));
        Accept(panel, {{"kind", 1}, {"pitch", 4}});
    });
    ExpectAdded(FeatureType::Knurl, 4);
    EXPECT_LT(Volume(knob), before);
}

TEST_F(DesktopPrintFeatureTest, JointsAlongASketchFillInBothBodies) {
    const auto lower = AddBox(60, 40, 20);
    const auto upper = AddBox(60, 40, 20, {0, 0, 20});
    Click(QStringLiteral("edgeJointButton"));
    EXPECT_EQ(session.ListFeatures().size(), 2U) << "it asks for a sketch first";
    AddSketch(Drawing().Chain({{0, 20}, {60, 20}}, false), 20.0);
    Select(lower);
    ClickAndUse(QStringLiteral("edgeJointButton"), [&](QDialog& panel) {
        EXPECT_TRUE(IsHidden(panel, "makes")) << "both bodies are filled in";
        EXPECT_TRUE(IsHidden(panel, "angle"));
        Kind(panel)->setCurrentIndex(2);
        EXPECT_EQ(panel.findChild<QDoubleSpinBox*>(QStringLiteral("count"))->value(), 5.0);
        Kind(panel)->setCurrentIndex(1);
        EXPECT_TRUE(IsHidden(panel, "count") && IsHidden(panel, "thickness"));
        EXPECT_FALSE(IsHidden(panel, "angle"));
        Accept(panel);
    });
    ExpectAdded(FeatureType::EdgeJoint, 4);
    EXPECT_EQ(session.ListFeatures().back().toolBodyId, upper);
    EXPECT_GT(Volume(lower), 48000);
    EXPECT_LT(Volume(upper), 48000);
}

TEST_F(DesktopPrintFeatureTest, PointsPlaceTwistLocksAndBoltPockets) {
    const auto lower = AddBox(60, 40, 20);
    const auto upper = AddBox(60, 40, 20, {0, 0, 20});
    AddSketch(Drawing().Mark({30, 20}), 20.0);
    Select(lower);
    ClickAndUse(QStringLiteral("twistLockButton"), [&](QDialog& panel) {
        EXPECT_TRUE(IsHidden(panel, "kind"));
        Accept(panel);
    });
    ExpectAdded(FeatureType::TwistLock, 4);
    EXPECT_GT(Volume(lower), 48000);
    EXPECT_LT(Volume(upper), 48000);

    AddSketch(Drawing().Mark({30, 20}), 40.0);
    Select(upper);
    const double before = Volume(upper);
    ClickAndAccept(QStringLiteral("boltPocketButton"));
    ExpectAdded(FeatureType::BoltPocket, 6);
    EXPECT_LT(Volume(upper), before);
}

TEST_F(DesktopPrintFeatureTest, TwoBodiesJoinWithoutASketch) {
    const auto wall = AddBox(80, 40, 6);
    AddBox(60, 6, 30, {10, 17, 6});
    Select(wall);
    ClickAndUse(QStringLiteral("bodyJointButton"), [&](QDialog& panel) {
        EXPECT_TRUE(IsHidden(panel, "width"));
        Kind(panel)->setCurrentIndex(1);
        EXPECT_EQ(panel.findChild<QDoubleSpinBox*>(QStringLiteral("count"))->value(), 2.0);
        EXPECT_FALSE(IsHidden(panel, "width"));
        Accept(panel);
    });
    ExpectAdded(FeatureType::BodyJoint, 3);
    EXPECT_LT(Volume(wall), 80 * 40 * 6);
}

TEST_F(DesktopPrintFeatureTest, HingeAndCouponNeedNoBody) {
    ClickAndAccept(QStringLiteral("printHingeButton"));
    ExpectAdded(FeatureType::PrintHinge, 1);
    EXPECT_EQ(session.ListBodies().size(), 2U);
    ClickAndAccept(QStringLiteral("fitCouponButton"), {{"kind", 1}, {"count", 5}});
    ExpectAdded(FeatureType::FitCoupon, 2);
    EXPECT_EQ(session.ListBodies().size(), 3U);
}

TEST_F(DesktopPrintFeatureTest, SplitForBedTellsTheSize) {
    AddBox(300, 40, 20);
    ClickAndUse(QStringLiteral("splitForBedButton"), [&](QDialog& panel) {
        EXPECT_TRUE(panel.findChild<QLabel*>(QStringLiteral("size"))->text().contains(QStringLiteral("300.0 x 40.0 x 20.0 mm")))
            << panel.findChild<QLabel*>(QStringLiteral("size"))->text().toStdString();
        Accept(panel);
    });
    ExpectAdded(FeatureType::SplitForBed, 2);
    EXPECT_GE(session.ListBodies().size(), 3U) << "two pieces and their pins";
}

} // namespace
