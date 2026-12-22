// Parts that are built by speaking.
#include "desktop_test_fixture.hpp"

#include "sketch_canvas.hpp"
#include "voice_control.hpp"

#include <QLineEdit>
#include <QPlainTextEdit>

using spark3d::ui::desktop::SketchCanvas;
using spark3d::ui::desktop::VoiceControl;

namespace {

class DesktopVoiceTest : public DesktopWorkspaceTest {
protected:
    VoiceControl voice{workspace};
    QStringList answers;
    bool allDone = true;

    DesktopVoiceTest() {
        QObject::connect(&voice, &VoiceControl::Answered, &voice, [this](const QString& heard, const QString& answer, bool done) {
            answers << heard + QStringLiteral(": ") + answer;
            allDone = allDone && done;
        });
    }

    /// Says something and waits for the answers. False when a command was refused.
    bool Say(const char* words, int commands = 1) {
        answers.clear();
        allDone = true;
        voice.Obey(QString::fromUtf8(words));
        EXPECT_TRUE(QTest::qWaitFor([&]() { return answers.size() >= commands || !allDone; }, 10000)) << words;
        QCoreApplication::processEvents();
        return allDone;
    }
    std::string Answer() const { return answers.join(QStringLiteral(" | ")).toStdString(); }
    double Volume() const {
        double sum = 0.0;
        for (const auto& body : session.ListBodies()) {
            sum += body.volume;
        }
        return sum;
    }
    spark3d::kernel::BoundingBox Box() const { return session.ListBodies().at(0).bounds; }
};

} // namespace

TEST_F(DesktopVoiceTest, APartIsBuiltCommandByCommand) {
    ASSERT_TRUE(Say("Start a sketch on the X-Z plane.")) << Answer();
    ASSERT_TRUE(workspace.SketchState().open);
    ASSERT_TRUE(Say("Draw a rectangle sixty by forty")) << Answer();
    EXPECT_FALSE(workspace.SketchState().constraintStatus.empty());
    // Seen from the front, this hole is on the left: the sketch plane looks at the part from the back.
    ASSERT_TRUE(Say("Circle, diameter ten, at fifteen, five")) << Answer();
    ASSERT_TRUE(Say("Finish sketch")) << Answer();
    EXPECT_FALSE(workspace.SketchState().open);
    ASSERT_TRUE(Say("Extrude ten millimeters")) << Answer();
    ASSERT_EQ(session.ListBodies().size(), 1u);
    const double plate = 60.0 * 40.0 * 10.0 - kPi * 25.0 * 10.0;
    EXPECT_NEAR(Volume(), plate, 1e-3);
    // It lies in the XZ plane: wide along X, high along Z, thick along Y.
    EXPECT_NEAR(Box().SizeX(), 60.0, 1e-6);
    EXPECT_NEAR(Box().SizeY(), 10.0, 1e-6);
    EXPECT_NEAR(Box().SizeZ(), 40.0, 1e-6);

    ASSERT_TRUE(Say("Sketch on the front face, circle diameter twenty at fifteen, zero, then cut four millimeters deep", 3)) << Answer();
    EXPECT_NEAR(Volume(), plate - kPi * 100.0 * 4.0, 1e-3) << Answer();
    ASSERT_TRUE(Say("Undo")) << Answer();
    EXPECT_NEAR(Volume(), plate, 1e-3);
    ASSERT_TRUE(Say("Cut through all")) << Answer();
    EXPECT_NEAR(Volume(), plate - kPi * 100.0 * 10.0, 1e-3);
    // Through the plate, which stands upright
    ASSERT_TRUE(Say("Hole 6")) << Answer();
    EXPECT_NEAR(Volume(), plate - kPi * (100.0 + 9.0) * 10.0, 1e-3);
}

TEST_F(DesktopVoiceTest, TheSketchIsFinishedWhenAFeatureIsAskedFor) {
    ASSERT_TRUE(Say("Start a sketch on the XY plane. Square 30. Extrude 10.", 3)) << Answer();
    EXPECT_FALSE(workspace.SketchState().open);
    EXPECT_NEAR(Volume(), 9000.0, 1e-3);
    ASSERT_TRUE(Say("Sketch on the top face, square ten, extrude five", 3)) << Answer();
    EXPECT_EQ(session.ListBodies().size(), 1u) << "a sketch on a face adds to its body";
    EXPECT_NEAR(Volume(), 9500.0, 1e-3);
}

TEST_F(DesktopVoiceTest, LinesFollowEachOther) {
    ASSERT_TRUE(Say("Start a sketch on the XY plane"));
    ASSERT_TRUE(Say("Line from 0, 0 to 40, 0")) << Answer();
    ASSERT_TRUE(Say("Line 10 up")) << Answer();
    ASSERT_TRUE(Say("Line 30 left")) << Answer();
    ASSERT_TRUE(Say("Line 20 up")) << Answer();
    ASSERT_TRUE(Say("Line 10 left")) << Answer();
    ASSERT_TRUE(Say("Close the shape")) << Answer();
    EXPECT_FALSE(Say("Close the shape")) << "it is closed already";
    ASSERT_TRUE(Say("Delete that")) << Answer();
    ASSERT_TRUE(Say("Close the shape")) << Answer();
    ASSERT_TRUE(Say("Extrude 5")) << Answer();
    EXPECT_NEAR(Volume(), (40.0 * 10.0 + 10.0 * 20.0) * 5.0, 1e-3);
}

TEST_F(DesktopVoiceTest, FeaturesChangeTheBody) {
    ASSERT_TRUE(Say("Box 40 by 30 by 20")) << Answer();
    ASSERT_TRUE(Say("Hole 6 at 10, 5")) << Answer();
    const double drilled = 24000.0 - kPi * 9.0 * 20.0;
    EXPECT_NEAR(Volume(), drilled, 1e-3);
    // Along X and Y from the middle of the face
    const auto round = session.ListFaces(session.ListBodies().front().id);
    EXPECT_TRUE(std::any_of(round.begin(), round.end(), [&](const auto& f) {
        const auto& b = f.info.bounds;
        return f.info.surfaceType == FaceSurfaceType::Cylinder && std::abs(0.5 * (b.min.x + b.max.x) - Box().min.x - 30.0) < 1e-3 &&
               std::abs(0.5 * (b.min.y + b.max.y) - Box().min.y - 20.0) < 1e-3;
    }));
    ASSERT_TRUE(Say("Change the diameter of the hole to 8")) << Answer();
    EXPECT_NEAR(Volume(), 24000.0 - kPi * 16.0 * 20.0, 1e-3);
    ASSERT_TRUE(Say("Set hole 1 diameter to 6")) << Answer();
    EXPECT_NEAR(Volume(), drilled, 1e-3);
    ASSERT_TRUE(Say("Fillet the vertical edges 3")) << Answer();
    EXPECT_NEAR(Volume(), drilled - (4.0 - kPi) * 9.0 * 20.0, 1e-3);
    ASSERT_TRUE(Say("Delete that")) << Answer();
    EXPECT_NEAR(Volume(), drilled, 1e-3);
    ASSERT_TRUE(Say("Chamfer the top edges 1")) << Answer();
    EXPECT_LT(Volume(), drilled);
    ASSERT_TRUE(Say("Undo"));
    ASSERT_TRUE(Say("Pull the right face 10")) << Answer();
    EXPECT_NEAR(Volume(), drilled + 30.0 * 20.0 * 10.0, 1e-3);
    ASSERT_TRUE(Say("Delete hole 1")) << Answer();
    EXPECT_NEAR(Volume(), 30000.0, 1e-3);
    ASSERT_TRUE(Say("Shell 2, open at the top")) << Answer();
    EXPECT_NEAR(Volume(), 30000.0 - 46.0 * 26.0 * 18.0, 1e-3);
}

TEST_F(DesktopVoiceTest, AllEdgesAndSelectedEdges) {
    ASSERT_TRUE(Say("Box 40 by 30 by 20"));
    ASSERT_TRUE(Say("Hole 6"));
    const double before = Volume();
    ASSERT_TRUE(Say("Fillet all edges one millimeter")) << Answer();
    EXPECT_LT(Volume(), before);
    ASSERT_TRUE(Say("Undo"));
    EXPECT_FALSE(Say("Fillet 2")) << "no edge is selected";
    Select(EdgeAt(session.ListBodies().front().id, {0, 0, 10}));
    ASSERT_TRUE(Say("Fillet 2")) << Answer();
    EXPECT_NEAR(Volume(), before - (1.0 - kPi / 4.0) * 4.0 * 20.0, 1e-3);
}

TEST_F(DesktopVoiceTest, RepeatsTheLastFeature) {
    ASSERT_TRUE(Say("Start a sketch on the XY plane, circle diameter 60, extrude 10", 3)) << Answer();
    ASSERT_TRUE(Say("Hole 5 at 20, 0")) << Answer();
    ASSERT_TRUE(Say("Circular pattern, 6 copies around Z")) << Answer();
    EXPECT_NEAR(Volume(), kPi * (900.0 - 6.0 * 6.25) * 10.0, 1e-2);
    ASSERT_TRUE(Say("Undo"));
    ASSERT_TRUE(Say("Mirror on the YZ plane")) << Answer();
    EXPECT_NEAR(Volume(), kPi * (900.0 - 2.0 * 6.25) * 10.0, 1e-2);
}

TEST_F(DesktopVoiceTest, SaysWhyNot) {
    EXPECT_FALSE(Say("Draw a rectangle 40 by 25"));
    EXPECT_NE(Answer().find("Start a sketch first"), std::string::npos) << Answer();
    EXPECT_FALSE(Say("Extrude 10"));
    EXPECT_FALSE(Say("Fillet all edges 2"));
    EXPECT_FALSE(Say("Finish sketch"));
    EXPECT_FALSE(Say("Sketch on the top face"));
    EXPECT_FALSE(Say("Tell me a story"));
    EXPECT_NE(Answer().find("I did not understand"), std::string::npos) << Answer();
    ASSERT_TRUE(Say("Start a sketch on the XY plane"));
    EXPECT_FALSE(Say("Draw a circle"));
    EXPECT_NE(Answer().find("Say the size"), std::string::npos) << Answer();
    // The commands after one that fails would build something else.
    EXPECT_FALSE(Say("Rectangle 40, then extrude 10"));
    EXPECT_EQ(answers.size(), 1);
    EXPECT_TRUE(workspace.SketchState().open);
    EXPECT_TRUE(session.ListFeatures().empty());
}

TEST_F(DesktopVoiceTest, ParametersPanelsAndButtons) {
    ASSERT_TRUE(session.SetGlobalParameter("width", "40").ok);
    ASSERT_TRUE(Say("Set width to sixty")) << Answer();
    EXPECT_NEAR(session.ListGlobalParameters().front().value, 60.0, 1e-9);

    ASSERT_TRUE(Say("Box 40 by 30 by 20"));
    // The panel keeps an event loop of its own, so the next words come while it is open.
    const auto sayWithPanel = [&](const char* words) {
        QTimer::singleShot(200, &voice, [&, words]() {
            EXPECT_NE(OpenDialog(), nullptr);
            voice.Obey(QString::fromUtf8(words));
        });
        answers.clear();
        allDone = true;
        voice.Obey(QStringLiteral("Hole"));
        EXPECT_TRUE(QTest::qWaitFor([&]() { return answers.size() == 2; }, 5000)) << Answer();
        QCoreApplication::processEvents();
        EXPECT_TRUE(allDone) << Answer();
        EXPECT_EQ(OpenDialog(), nullptr);
    };
    sayWithPanel("Cancel");
    EXPECT_EQ(session.ListFeatures().size(), 1u);
    EXPECT_FALSE(Say("OK")) << "no panel is open";
    sayWithPanel("Shell 2"); // A new command takes the place of the open panel.
    EXPECT_NEAR(Volume(), 24000.0 - 36.0 * 26.0 * 18.0, 1e-3);
    for (const auto* view : {"Front view", "Home view", "Zoom all", "Select the top face", "Look at this face"}) {
        EXPECT_TRUE(Say(view)) << view << Answer();
    }
}

TEST_F(DesktopVoiceTest, TheWindowTakesTypedWords) {
    Click(QStringLiteral("voiceButton"));
    auto* window = workspace.findChild<QDialog*>(QStringLiteral("voiceDialog"));
    ASSERT_NE(window, nullptr);
    EXPECT_FALSE(window->isModal());
    auto* words = window->findChild<QLineEdit*>(QStringLiteral("voiceWords"));
    auto* log = window->findChild<QPlainTextEdit*>(QStringLiteral("voiceLog"));
    words->setText(QStringLiteral("box 10 by 10 by 10"));
    QTest::keyClick(words, Qt::Key_Return);
    EXPECT_TRUE(QTest::qWaitFor([&]() { return session.ListBodies().size() == 1; }, 5000));
    EXPECT_TRUE(log->toPlainText().contains(QStringLiteral("Added Box1"))) << log->toPlainText().toStdString();
    EXPECT_TRUE(words->text().isEmpty());
    EXPECT_TRUE(window->isVisible());
    window->close();
}
