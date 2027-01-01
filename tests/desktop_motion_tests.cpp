// The Motion tab and Free Mode: studies in the document, the player, the grapher, files, and parts that go back.
#include "desktop_test_fixture.hpp"
#include "free_mode_controller.hpp"
#include "motion_controller.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/component_copy.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QDockWidget>
#include <QSlider>
#include <QTabWidget>
#include <QTreeWidget>

namespace {

namespace param = spark3d::document::param;
using namespace spark3d::motion;
using spark3d::assembly::ConstraintKind;
using spark3d::ui::desktop::FreeModeController;

/// A grounded block, and a bar that hangs on it and can turn about Y.
class DesktopMotionTest : public DesktopWorkspaceTest {
protected:
    void SetUp() override {
        const auto block = Place("block", 20, 20, 20, {-10, -30, -10}, true);
        const auto bar = Place("bar", 100, 10, 10, {0, 0, -5}, false);
        FeatureNode hinge;
        hinge.type = FeatureType::Constraint;
        hinge.toolBodyId = block;
        hinge.toolFaceId = Face(block, {0, -1, 0});
        hinge.targetBodyId = bar;
        hinge.parameters = {{param::kKind, static_cast<double>(ConstraintKind::Rotational)}, {param::kAsBuilt, 1.0}};
        const auto added = session.AddFeature(hinge);
        ASSERT_TRUE(added.ok) << added.error;
        workspace.RefreshFromDocument();
        start = session.ListFeatures()[1].plane;
    }
    std::string Place(const char* name, double x, double y, double z, Vec3 at, bool grounded) {
        DocumentSession part;
        FeatureNode box;
        box.type = FeatureType::Box;
        box.parameters = {{param::kDx, x}, {param::kDy, y}, {param::kDz, z}};
        EXPECT_TRUE(part.AddFeature(box).ok);
        const std::filesystem::path path(folder.filePath(QString::fromLatin1(name) + QStringLiteral(".SPARK")).toStdU16String());
        EXPECT_TRUE(spark3d::document::SaveDocument(part.ExportState(), path).ok);
        FeatureNode f;
        f.type = FeatureType::Component;
        f.name = name;
        f.componentFile = spark3d::document::ComponentFileName(path);
        f.component = library.Load(f.componentFile);
        f.plane.origin = at;
        f.parameters[param::kGrounded] = grounded ? 1.0 : 0.0;
        const auto added = session.AddFeature(f);
        EXPECT_TRUE(added.ok) << added.error;
        return session.ListBodies().back().id;
    }
    [[nodiscard]] MotionBook Book() const {
        const auto read = BookFromJson(session.Record(kMotionRecord));
        EXPECT_TRUE(read) << read.error;
        return read.value;
    }
    void AddStudy(double seconds) {
        Click(QStringLiteral("openMotionButton"));
        ClickAndAccept(QStringLiteral("motionStudyButton"), {{QStringLiteral("seconds"), seconds}});
        ASSERT_EQ(Book().studies.size(), 1U) << Error();
    }
    [[nodiscard]] QString Answer() const { return workspace.findChild<QLabel*>(QStringLiteral("motionAnswer"))->text(); }
    [[nodiscard]] bool IsAtStart() const {
        const auto now = session.ListFeatures()[1].plane;
        return now.origin.x == start.origin.x && now.origin.y == start.origin.y && now.origin.z == start.origin.z && now.normal.z == start.normal.z &&
               now.xDir.x == start.xDir.x;
    }

    spark3d::document::ComponentLibrary library;
    spark3d::kernel::Plane3 start;
};

} // namespace

TEST_F(DesktopMotionTest, AStudyRunsAndTheDocumentStaysAsItIs) {
    AddStudy(0.3);
    ClickAndAccept(QStringLiteral("motionMotorButton"), {{QStringLiteral("rpm"), 60}});
    ASSERT_EQ(Book().studies.front().drivers.size(), 1U) << Error();
    EXPECT_EQ(Book().studies.front().drivers.front().name, "Motor 1");
    const auto contents = session.ContentId();
    Click(QStringLiteral("motionRunButton"));
    EXPECT_FALSE(Answer().isEmpty()) << status;
    EXPECT_EQ(session.ContentId(), contents);
    EXPECT_TRUE(IsAtStart());
    Click(QStringLiteral("motionGraphButton"));
    EXPECT_TRUE(workspace.findChild<QDockWidget*>(QStringLiteral("motionGraphDock"))->isVisibleTo(&workspace));
    EXPECT_GT(workspace.findChild<QTreeWidget*>(QStringLiteral("motionCurves"))->topLevelItemCount(), 2);
    const auto table = Export(QStringLiteral("motionTableButton"), QStringLiteral("motion.csv"));
    EXPECT_GT(table.count('\n'), 15);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_TRUE(Book().studies.front().drivers.empty()) << "the motor is one step";
}

TEST_F(DesktopMotionTest, WithoutAnAssemblyThereIsNothingToMove) {
    while (!session.ListFeatures().empty()) {
        ASSERT_TRUE(session.Undo().ok);
    }
    workspace.RefreshFromDocument();
    Click(QStringLiteral("openMotionButton"));
    Click(QStringLiteral("motionStudyButton"));
    EXPECT_NE((status + Error()).find("needs an assembly"), std::string::npos) << status;
    EXPECT_TRUE(Book().studies.empty());
}

TEST_F(DesktopMotionTest, WithoutGravityALoosePartStaysAndWithItIsNotShownTooFarAway) {
    const auto loose = Place("loose", 10, 10, 10, {0, 200, 0}, false);
    workspace.RefreshFromDocument();
    auto* free = FreeModeController::Of(workspace);
    auto* view = new spark3d::viewport::ViewportWidget(&workspace);
    workspace.AttachViewport(view);
    double away = 0.0;
    QObject::connect(view, &spark3d::viewport::ViewportWidget::BodiesShifted, &workspace, [&](const std::vector<spark3d::viewport::BodyShift>& shifts) {
        for (const auto& shift : shifts) {
            if (shift.bodyId == loose) {
                away = std::abs(shift.motion.origin.z);
            }
        }
    });
    Click(QStringLiteral("freeModeButton")); // Makes the bar with the choices.
    ASSERT_TRUE(free->IsRunning()) << status << Error();
    QTest::qWait(1500);
    EXPECT_GT(away, 500.0) << "it falls";
    EXPECT_LT(away, 4000.0);
    Click(QStringLiteral("freeModePutBack"));
    auto* gravity = workspace.findChild<QComboBox*>(QStringLiteral("freeModeGravity"));
    ASSERT_NE(gravity, nullptr);
    gravity->setCurrentIndex(gravity->count() - 1);
    Click(QStringLiteral("freeModeButton"));
    ASSERT_TRUE(free->IsRunning());
    away = 0.0;
    QTest::qWait(500);
    EXPECT_LT(away, 1e-3);
    Click(QStringLiteral("freeModePutBack"));
    workspace.AttachViewport(nullptr);
    delete view;
}

TEST_F(DesktopMotionTest, FreeModePutsEverythingBackOrKeepsIt) {
    auto* free = FreeModeController::Of(workspace);
    ASSERT_NE(free, nullptr);
    auto* view = new spark3d::viewport::ViewportWidget(&workspace);
    workspace.AttachViewport(view);
    Click(QStringLiteral("freeModeButton"));
    ASSERT_TRUE(free->IsRunning()) << status << Error();
    QTest::qWait(300);
    Click(QStringLiteral("freeModePutBack"));
    EXPECT_FALSE(free->IsRunning());
    EXPECT_TRUE(IsAtStart());

    Click(QStringLiteral("freeModeButton"));
    ASSERT_TRUE(free->IsRunning());
    QTest::qWait(300);
    const auto steps = session.ContentId();
    Click(QStringLiteral("freeModeKeep"));
    EXPECT_FALSE(free->IsRunning());
    EXPECT_NE(session.ContentId(), steps) << status;
    EXPECT_FALSE(IsAtStart()) << "the bar has fallen";
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_TRUE(IsAtStart());
    workspace.AttachViewport(nullptr);
    delete view;
}

TEST_F(DesktopMotionTest, KeepPositionLeavesThePartsWhereThePlayerShowsThem) {
    AddStudy(0.2);
    Click(QStringLiteral("motionKeepButton"));
    EXPECT_NE((status + Error()).find("Run the study"), std::string::npos) << status;
    Click(QStringLiteral("motionRunButton"));
    workspace.findChild<QSlider*>(QStringLiteral("motionSlider"))->setValue(100);
    EXPECT_TRUE(IsAtStart());
    Click(QStringLiteral("motionKeepButton"));
    EXPECT_FALSE(IsAtStart()) << status << Error();
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_TRUE(IsAtStart());
}
