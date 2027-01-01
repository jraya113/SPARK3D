#include "desktop_test_fixture.hpp"

#include "../ui/desktop/src/kicad_controller.hpp"
#include "../ui/desktop/src/parameter_dialog.hpp"

#include "spark3d/electronics/kicad_libraries.hpp"

#include <QDir>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QSettings>
#include <QStringList>
#include <QTest>

#include <string>
#include <utility>
#include <vector>

namespace {

using spark3d::ui::desktop::KicadController;
using spark3d::ui::desktop::ParameterDialog;

/// Clicks the KiCad commands. Nothing starts, the test keeps what would.
class DesktopKicadTest : public DesktopWorkspaceTest {
protected:
    DesktopKicadTest() {
        Write(folder.filePath(QStringLiteral("kicad/bin/") + kCli));
        qputenv("SPARK3D_TOOLCHAINS_DIR", QFile::encodeName(folder.path()));
        qputenv("KICAD_CONFIG_HOME", QFile::encodeName(folder.filePath(QStringLiteral("settings"))));
        Forget();
        Kicad().SetStarter([this](const QStringList& command, const QString& place) {
            started << command;
            startedIn = place;
            return canStart;
        });
    }
    ~DesktopKicadTest() override {
        before_.isNull() ? qunsetenv("SPARK3D_TOOLCHAINS_DIR") : qputenv("SPARK3D_TOOLCHAINS_DIR", before_);
        qunsetenv("KICAD_CONFIG_HOME");
        Forget();
    }

    /// What the last test chose
    static void Forget() {
        QSettings(QSettings::IniFormat, QSettings::UserScope, QStringLiteral("Spark Designer"), QStringLiteral("Desktop")).remove(QStringLiteral("kicad"));
        spark3d::electronics::SetKicadLibraryFolder({});
    }

    /// Enters a folder in the panel of KiCad Libraries and returns what the panel says, or nothing when it has closed.
    QString ChooseLibraries(const QString& place) {
        QString message;
        ClickAndUse(QStringLiteral("kicadLibrariesButton"), [&](QDialog& panel) {
            panel.findChild<QLineEdit*>(QStringLiteral("libraryFolder"))->setText(place);
            panel.accept();
            message = dynamic_cast<ParameterDialog&>(panel).Message();
            if (!message.isEmpty()) {
                panel.reject();
            }
        });
        return message;
    }

    /// KiCad's list of symbols
    [[nodiscard]] QByteArray Symbols() const {
        QFile file(folder.filePath(QStringLiteral("settings/10.0/sym-lib-table")));
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }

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
    ASSERT_EQ(started.size(), 2) << Error();
    EXPECT_EQ(QFileInfo(started[0]).completeBaseName().toStdString(), "pcbnew"); // It has no project.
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
        {"gerberViewerButton", "--frame=gerb"},
        {"circuitCalculatorButton", "--frame=calc"},
        {"circuitSheetButton", "--frame=ds"},
    };
    for (const auto& [button, frame] : tools) {
        started.clear();
        Click(QString::fromLatin1(button));
        EXPECT_EQ(Last(started), frame) << button;
    }
    Click(QStringLiteral("footprintEditorButton"));
    EXPECT_EQ(QFileInfo(started.back()).completeBaseName().toStdString(), "kicad"); // Alone, it would have no libraries.
    EXPECT_NE(status.find("Click Footprint Editor"), std::string::npos) << status;
    Click(QStringLiteral("imageConverterButton"));
    EXPECT_EQ(QFileInfo(started.back()).completeBaseName().toStdString(), "bitmap2component"); // A program of its own
}

TEST_F(DesktopKicadTest, AFolderWithLibrariesIsListedForKicad) {
    const QString parts = folder.filePath(QStringLiteral("My parts"));
    Write(parts + QStringLiteral("/Motors.kicad_sym"));
    EXPECT_EQ(ChooseLibraries(parts), QString());
    EXPECT_NE(status.find("1 with symbols, 0 with footprints"), std::string::npos) << status;
    EXPECT_TRUE(Symbols().contains("Spark Designer")) << Symbols().toStdString();

    // KiCad's own start, or an import of older settings, can replace the list. The next start from here corrects it.
    ASSERT_TRUE(QFile::remove(folder.filePath(QStringLiteral("settings/10.0/sym-lib-table"))));
    Click(QStringLiteral("kicadButton"));
    EXPECT_TRUE(Symbols().contains("Spark Designer"));
    EXPECT_FALSE(started.isEmpty());

    // A drive can be away for a while. KiCad starts without it, and the choice stays.
    ASSERT_TRUE(QDir().rename(parts, parts + QStringLiteral("2")));
    started.clear();
    Click(QStringLiteral("kicadButton"));
    EXPECT_FALSE(started.isEmpty());
    EXPECT_FALSE(Symbols().contains("Spark Designer"));
    EXPECT_NE(status.find("is not there now"), std::string::npos) << status;
    ASSERT_TRUE(QDir().rename(parts + QStringLiteral("2"), parts));
    Click(QStringLiteral("kicadButton"));
    EXPECT_TRUE(Symbols().contains("Spark Designer"));

    EXPECT_EQ(ChooseLibraries({}), QString());
    EXPECT_FALSE(Symbols().contains("Spark Designer")) << "without a folder, the line goes away";
}

TEST_F(DesktopKicadTest, AFolderWithoutLibrariesIsRefused) {
    EXPECT_TRUE(ChooseLibraries(folder.filePath(QStringLiteral("missing"))).contains(QStringLiteral("does not exist")));
    ASSERT_TRUE(QDir(folder.path()).mkdir(QStringLiteral("empty")));
    EXPECT_TRUE(ChooseLibraries(folder.filePath(QStringLiteral("empty"))).contains(QStringLiteral("no libraries")));
    EXPECT_FALSE(Symbols().contains("Spark Designer"));
}

TEST_F(DesktopKicadTest, AFailureIsReported) {
    canStart = false;
    Click(QStringLiteral("kicadButton"));
    EXPECT_NE(Error().find("could not be started"), std::string::npos) << Error();
}

} // namespace
