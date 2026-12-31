#include "desktop_test_fixture.hpp"

#include "../ui/desktop/src/kicad_controller.hpp"

#include <QDir>
#include <QFile>
#include <QLabel>
#include <QStringList>
#include <QTest>

#include <string>
#include <utility>
#include <vector>

namespace {

using spark3d::ui::desktop::KicadController;

/// Clicks the KiCad commands. Nothing starts, the test keeps what would.
class DesktopKicadTest : public DesktopWorkspaceTest {
protected:
    DesktopKicadTest() {
        Write(folder.filePath(QStringLiteral("kicad/bin/") + kCli));
        qputenv("SPARK3D_TOOLCHAINS_DIR", QFile::encodeName(folder.path()));
        Kicad().SetStarter([this](const QStringList& command, const QString& place) {
            started << command;
            startedIn = place;
            return canStart;
        });
    }
    ~DesktopKicadTest() override { before_.isNull() ? qunsetenv("SPARK3D_TOOLCHAINS_DIR") : qputenv("SPARK3D_TOOLCHAINS_DIR", before_); }

    [[nodiscard]] KicadController& Kicad() const { return *KicadController::Of(workspace); }

    static void Write(const QString& path, const QByteArray& text = {}) {
        QDir().mkpath(QFileInfo(path).path());
        QFile file(path);
        ASSERT_TRUE(file.open(QIODevice::WriteOnly)) << path.toStdString();
        file.write(text);
    }

    void MakeCircuit(const QString& file) {
        ClickAndUse(QStringLiteral("newCircuitButton"), [&](QDialog& panel) {
            PickFile(file);
            Accept(panel, {{QStringLiteral("boardLength"), 80.0}, {QStringLiteral("boardWidth"), 50.0}});
        });
    }

    [[nodiscard]] static std::string Last(const QStringList& words) { return words.isEmpty() ? std::string() : words.back().toStdString(); }

    QStringList started;
    QString startedIn;
    bool canStart = true;

private:
#ifdef Q_OS_WIN
    static constexpr const char* kCliName = "kicad-cli.exe";
#else
    static constexpr const char* kCliName = "kicad-cli";
#endif
    const QString kCli = QString::fromLatin1(kCliName);
    const QByteArray before_ = qgetenv("SPARK3D_TOOLCHAINS_DIR");
};

TEST_F(DesktopKicadTest, ANewCircuitGetsAFolderAndOpens) {
    MakeCircuit(folder.filePath(QStringLiteral("Lamp.kicad_pro")));
    const QString project = folder.filePath(QStringLiteral("Lamp/Lamp.kicad_pro"));
    ASSERT_EQ(started.size(), 2) << Error();
    EXPECT_EQ(Last(started), project.toStdString());
    EXPECT_EQ(startedIn, folder.filePath(QStringLiteral("Lamp")));
    EXPECT_TRUE(QFile::exists(project));
    QFile board(folder.filePath(QStringLiteral("Lamp/Lamp.kicad_pcb")));
    ASSERT_TRUE(board.open(QIODevice::ReadOnly));
    EXPECT_TRUE(board.readAll().contains("(start 108.5 80)")); // 80 by 50 mm around the middle of the sheet
    EXPECT_EQ(Kicad().Board(), board.fileName());

    // The same name again must not touch the first circuit.
    started.clear();
    MakeCircuit(folder.filePath(QStringLiteral("Lamp.kicad_pro")));
    EXPECT_TRUE(started.isEmpty());
    EXPECT_NE(Error().find("is there already"), std::string::npos) << Error();
}

TEST_F(DesktopKicadTest, SavingTheBoardInKicadIsAnnounced) {
    MakeCircuit(folder.filePath(QStringLiteral("Lamp.kicad_pro")));
    const QString board = Kicad().Board();
    // As KiCad saves: a new file takes the place of the old one.
    QTest::qWait(50);
    const QString fresh = board + QStringLiteral(".new");
    Write(fresh, "(kicad_pcb)");
    ASSERT_TRUE(QFile::remove(board));
    ASSERT_TRUE(QFile::rename(fresh, board));
    const auto notice = [this]() {
        const auto* label = workspace.findChild<QLabel*>(QStringLiteral("boardNotice"));
        return label ? label->text() : QString();
    };
    EXPECT_TRUE(QTest::qWaitFor([&notice]() { return notice().startsWith(QStringLiteral("Lamp.kicad_pcb was saved in KiCad")); }, 5000));
    EXPECT_EQ(Error(), "") << "voice control and AI programs would take it for a failure";
}

TEST_F(DesktopKicadTest, EditCircuitOpensTheProjectOfABoard) {
    const QString board = folder.filePath(QStringLiteral("fan.kicad_pcb"));
    Write(board);
    PickFile(board);
    Click(QStringLiteral("editCircuitButton"));
    ASSERT_EQ(started.size(), 3) << Error();
    EXPECT_EQ(started[1], QStringLiteral("--frame=pcb")); // It has no project.
    EXPECT_EQ(Last(started), board.toStdString());

    const QString project = folder.filePath(QStringLiteral("fan.kicad_pro"));
    Write(project);
    started.clear();
    PickFile(board);
    Click(QStringLiteral("editCircuitButton"));
    ASSERT_EQ(started.size(), 2) << Error();
    EXPECT_EQ(Last(started), project.toStdString());
}

TEST_F(DesktopKicadTest, ToolsOpenTheirOwnWindows) {
    const std::vector<std::pair<const char*, const char*>> tools{
        {"footprintEditorButton", "--frame=fpedit"},
        {"gerberViewerButton", "--frame=gerb"},
        {"circuitCalculatorButton", "--frame=calc"},
        {"circuitSheetButton", "--frame=ds"},
    };
    for (const auto& [button, frame] : tools) {
        started.clear();
        Click(QString::fromLatin1(button));
        EXPECT_EQ(Last(started), frame) << button;
    }
    Click(QStringLiteral("imageConverterButton"));
    EXPECT_EQ(QFileInfo(started.back()).completeBaseName().toStdString(), "bitmap2component"); // A program of its own
}

TEST_F(DesktopKicadTest, AFailureIsReported) {
    canStart = false;
    Click(QStringLiteral("kicadButton"));
    EXPECT_NE(Error().find("could not be started"), std::string::npos) << Error();
}

} // namespace
