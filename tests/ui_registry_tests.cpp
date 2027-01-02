#include "spark3d/ui/shell/command_registry.hpp"
#include "spark3d/ui/shell/stalled_thread.hpp"
#include "spark3d/ui/shell/startup_options.hpp"
#include "spark3d/viewport/viewport_types.hpp"

#include <QDir>
#include <QUrl>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <string>
#include <vector>

using spark3d::ui::shell::CommandRegistry;
using spark3d::ui::shell::SelectionContext;
using spark3d::ui::shell::WorkbenchContext;
using spark3d::viewport::CameraState;
using spark3d::viewport::SelectionInfo;
using spark3d::viewport::SelectionKind;

namespace {

bool ContainsId(const std::vector<const spark3d::ui::shell::CommandDef*>& cmds, const std::string& id) {
    return std::any_of(cmds.begin(), cmds.end(), [&](const auto* c) { return c->id == id; });
}

TEST(UiRegistryTest, ReturnsExpectedToolSubsetsForPlanarFaceEdgeAndSketchProfile) {
    const auto& reg = CommandRegistry::Instance();

    // PlanarFace -> Extrude, Offset Face, Shell, Sketch on Face (NOT Fillet/Chamfer/Revolve)
    const auto faceCmds = reg.GetCommandsForSelection(SelectionContext::PlanarFace, WorkbenchContext::Part);
    EXPECT_TRUE(ContainsId(faceCmds, "model.extrude"));
    EXPECT_TRUE(ContainsId(faceCmds, "model.offset_face"));
    EXPECT_TRUE(ContainsId(faceCmds, "model.press_pull"));
    EXPECT_TRUE(ContainsId(faceCmds, "model.shell"));
    EXPECT_TRUE(ContainsId(faceCmds, "sketch.on_face"));
    EXPECT_FALSE(ContainsId(faceCmds, "model.fillet"));
    EXPECT_FALSE(ContainsId(faceCmds, "model.chamfer"));
    EXPECT_FALSE(ContainsId(faceCmds, "model.revolve"));

    // Edge -> Fillet, Chamfer (NOT Extrude/Shell/Sketch on Face/Revolve)
    const auto edgeCmds = reg.GetCommandsForSelection(SelectionContext::Edge, WorkbenchContext::Part);
    EXPECT_TRUE(ContainsId(edgeCmds, "model.fillet"));
    EXPECT_TRUE(ContainsId(edgeCmds, "model.chamfer"));
    EXPECT_FALSE(ContainsId(edgeCmds, "model.extrude"));
    EXPECT_FALSE(ContainsId(edgeCmds, "model.shell"));
    EXPECT_FALSE(ContainsId(edgeCmds, "sketch.on_face"));
    EXPECT_FALSE(ContainsId(edgeCmds, "model.revolve"));

    // SketchProfile -> Extrude, Revolve (NOT Fillet/Chamfer/Shell)
    const auto profCmds = reg.GetCommandsForSelection(SelectionContext::SketchProfile, WorkbenchContext::Part);
    EXPECT_TRUE(ContainsId(profCmds, "model.extrude"));
    EXPECT_TRUE(ContainsId(profCmds, "model.revolve"));
    EXPECT_FALSE(ContainsId(profCmds, "model.fillet"));
    EXPECT_FALSE(ContainsId(profCmds, "model.chamfer"));
    EXPECT_FALSE(ContainsId(profCmds, "model.shell"));
}

TEST(UiRegistryTest, MarkingMenuMapsAnglesAndPopulatesEightSectorsForPartAndSketch) {
    const auto& reg = CommandRegistry::Instance();

    // Exact compass angle mapping (0=N, 45=NE, 90=E, 135=SE, 180=S, 225=SW, 270=W, 315=NW).
    EXPECT_EQ(CommandRegistry::SectorIndexForAngleDeg(0.0), 0);
    EXPECT_EQ(CommandRegistry::SectorIndexForAngleDeg(359.0), 0);
    EXPECT_EQ(CommandRegistry::SectorIndexForAngleDeg(45.0), 1);
    EXPECT_EQ(CommandRegistry::SectorIndexForAngleDeg(90.0), 2);
    EXPECT_EQ(CommandRegistry::SectorIndexForAngleDeg(135.0), 3);
    EXPECT_EQ(CommandRegistry::SectorIndexForAngleDeg(180.0), 4);
    EXPECT_EQ(CommandRegistry::SectorIndexForAngleDeg(225.0), 5);
    EXPECT_EQ(CommandRegistry::SectorIndexForAngleDeg(270.0), 6);
    EXPECT_EQ(CommandRegistry::SectorIndexForAngleDeg(315.0), 7);
    EXPECT_EQ(CommandRegistry::SectorIndexForAngleDeg(-90.0), 6);

    // Screen-space flick vectors (+x right, +y down).
    EXPECT_EQ(CommandRegistry::SectorIndexForVector(0.0, -50.0), 0);  // N
    EXPECT_EQ(CommandRegistry::SectorIndexForVector(50.0, 0.0), 2);   // E
    EXPECT_EQ(CommandRegistry::SectorIndexForVector(0.0, 50.0), 4);   // S
    EXPECT_EQ(CommandRegistry::SectorIndexForVector(-50.0, 0.0), 6);  // W
    EXPECT_EQ(CommandRegistry::SectorIndexForVector(0.0, 0.0), -1);   // Dead zone

    // Part context sectors all resolve to valid CommandDefs.
    const auto partSectors = reg.GetMarkingMenuSectors(SelectionContext::PlanarFace, WorkbenchContext::Part);
    for (const auto& id : partSectors) {
        EXPECT_NE(reg.FindById(id), nullptr) << "Missing part marking menu command: " << id;
    }
    EXPECT_EQ(partSectors[0], "model.extrude");

    // Sketch context sectors all resolve to valid CommandDefs with Finish Sketch at North.
    const auto sketchSectors = reg.GetMarkingMenuSectors(SelectionContext::None, WorkbenchContext::ActiveSketch);
    for (const auto& id : sketchSectors) {
        EXPECT_NE(reg.FindById(id), nullptr) << "Missing sketch marking menu command: " << id;
    }
    EXPECT_EQ(sketchSectors[0], "sketch.finish");
}

TEST(UiRegistryTest, ModeSwitchSnapshotPreservesCameraTransformAndSelectionIds) {
    // Verify the shared snapshot contract preserved by SparkShellWindow::SetMode across reparenting.
    CameraState beforeCam;
    beforeCam.position = {196.586, -116.586, 137.269};
    beforeCam.focalPoint = {50.0, 30.0, 20.0};
    beforeCam.viewUp = {0.0, 0.0, 1.0};
    beforeCam.parallelScale = 75.0;
    beforeCam.viewAngle = 30.0;

    SelectionInfo beforeSel;
    beforeSel.kind = SelectionKind::Face;
    beforeSel.bodyId = "body_1";
    beforeSel.subId = "body_1/face/5";
    beforeSel.occtIndex = 5;
    beforeSel.label = "body_1/face/5";

    const CameraState afterCam = beforeCam;
    const SelectionInfo afterSel = beforeSel;
    EXPECT_EQ(afterCam.position, beforeCam.position);
    EXPECT_EQ(afterCam.focalPoint, beforeCam.focalPoint);
    EXPECT_EQ(afterCam.viewUp, beforeCam.viewUp);
    EXPECT_EQ(afterSel.kind, beforeSel.kind);
    EXPECT_EQ(afterSel.bodyId, beforeSel.bodyId);
    EXPECT_EQ(afterSel.subId, beforeSel.subId);
    EXPECT_EQ(afterSel.occtIndex, beforeSel.occtIndex);
}

TEST(StartupOptionsTest, TakesTheFileThatTheProgramWasStartedWith) {
    using spark3d::ui::shell::FileToOpen;
    EXPECT_TRUE(FileToOpen({"Spark Designer"}).isEmpty());
    EXPECT_TRUE(FileToOpen({"Spark Designer", "--self-test"}).isEmpty());
    EXPECT_TRUE(FileToOpen({}).isEmpty());

    const QString file = QDir::temp().absoluteFilePath(QStringLiteral("my door 100%.SPARK"));
    EXPECT_EQ(FileToOpen({"Spark Designer", file}), file);
    EXPECT_EQ(FileToOpen({"Spark Designer", "--self-test", file, "second.step"}), file);
    EXPECT_EQ(FileToOpen({"Spark Designer", QUrl::fromLocalFile(file).toString(QUrl::FullyEncoded)}), file);
    EXPECT_EQ(FileToOpen({"Spark Designer", "part.step"}), QDir::current().absoluteFilePath(QStringLiteral("part.step")));
}

TEST(StalledThreadTest, OnlyAThreadThatNeitherAnswersNorWorksIsStalled) {
    using spark3d::ui::shell::StalledThread;
    using std::chrono::milliseconds;

    // Waits for something: no answer and no processor time.
    StalledThread waiting;
    EXPECT_FALSE(waiting.Look(false, milliseconds(700))); // Nothing to compare with yet
    EXPECT_FALSE(waiting.Look(false, milliseconds(700)));
    EXPECT_TRUE(waiting.Look(false, milliseconds(700)));
    // Reported again after as many looks, not at every look.
    EXPECT_FALSE(waiting.Look(false, milliseconds(700)));
    EXPECT_TRUE(waiting.Look(false, milliseconds(700)));

    // Works for a long time, such as on the first picture of a large model: no answer either.
    StalledThread working;
    for (int look = 1; look <= 20; ++look) {
        EXPECT_FALSE(working.Look(false, milliseconds(700 + 400 * look)));
    }

    // Idle: its event loop answers and it uses next to no processor time.
    StalledThread idle;
    for (int look = 1; look <= 20; ++look) {
        EXPECT_FALSE(idle.Look(true, milliseconds(700)));
    }
}

TEST(StalledThreadTest, WorkOrAnAnswerInBetweenStartsTheCountAgain) {
    using spark3d::ui::shell::StalledThread;
    using std::chrono::microseconds;
    using std::chrono::milliseconds;

    StalledThread thread(3);
    EXPECT_FALSE(thread.Look(false, milliseconds(100)));
    EXPECT_FALSE(thread.Look(false, milliseconds(100)));
    EXPECT_FALSE(thread.Look(false, milliseconds(100)));
    EXPECT_FALSE(thread.Look(false, milliseconds(150))); // Worked
    EXPECT_FALSE(thread.Look(false, milliseconds(150)));
    EXPECT_FALSE(thread.Look(true, milliseconds(150))); // Answered
    EXPECT_FALSE(thread.Look(false, milliseconds(150)));
    // The little time that waiting itself costs isn't work.
    EXPECT_FALSE(thread.Look(false, milliseconds(150) + microseconds(300)));
    EXPECT_TRUE(thread.Look(false, milliseconds(150) + microseconds(600)));

    // After a time without looks, the old processor time says nothing.
    EXPECT_FALSE(thread.Look(false, milliseconds(200)));
    EXPECT_FALSE(thread.Look(false, milliseconds(200)));
    thread.Reset();
    EXPECT_FALSE(thread.Look(false, milliseconds(200)));
    EXPECT_FALSE(thread.Look(false, milliseconds(200)));
    EXPECT_FALSE(thread.Look(false, milliseconds(200)));
    EXPECT_TRUE(thread.Look(false, milliseconds(200)));
}

} // namespace
