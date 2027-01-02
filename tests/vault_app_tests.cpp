// The program Spark Vault together with a real server on this computer.
#include "spark_programs.hpp"
#include "settings.hpp"
#include "spark3d/io/file_formats.hpp"
#include "spark3d/services/pdm/vault.hpp"
#include "spark3d/services/pdm/vault_server.hpp"
#include "spark3d/ui/desktop/open_handover.hpp"
#include "spark3d/ui/help/about_window.hpp"
#include "spark3d/ui/help/manual.hpp"
#include "spark3d/ui/help/manual_window.hpp"
#include "spark3d/ui/icons/icon_library.hpp"
#include "vault_window.hpp"

#include <gtest/gtest.h>

#include <QApplication>
#include <QCryptographicHash>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QInputMethodEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>
#include <QSplitter>
#include <QStatusBar>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTest>
#include <QTextBrowser>
#include <QThread>
#include <QTimer>
#include <QToolButton>

#include <filesystem>
#include <functional>
#include <memory>
#include <set>
#include <utility>
#include <vector>

namespace {

namespace pdm = spark3d::services::pdm;
namespace fs = std::filesystem;
namespace ui = spark3d::ui;
using namespace spark3d::ui::vault_app;
using Programs = std::vector<Program>;

void Write(const QString& path, const QByteArray& text, bool program = false) {
    QDir().mkpath(QFileInfo(path).path());
    QFile file(path);
    ASSERT_TRUE(file.open(QIODevice::WriteOnly)) << path.toStdString();
    file.write(text);
    file.close();
    if (program) {
        file.setPermissions(file.permissions() | QFileDevice::ExeOwner | QFileDevice::ExeUser);
    }
}

TEST(VaultProgramsTest, EachFileOpensInTheProgramThatItBelongsTo) {
    EXPECT_EQ(ProgramsFor(QStringLiteral("Pump.winst")), Programs{Program::Instructor});
    EXPECT_EQ(ProgramsFor(QStringLiteral("Pump.WINST")), Programs{Program::Instructor});
    EXPECT_EQ(ProgramsFor(QStringLiteral("Pump.SPARK")), (Programs{Program::Spark3d, Program::SparkBuild, Program::Instructor}));
    EXPECT_EQ(ProgramsFor(QStringLiteral("Pump.SPARKP")), (Programs{Program::Spark3d, Program::SparkBuild, Program::Instructor}));
    EXPECT_EQ(ProgramsFor(QStringLiteral("Pump.SPARKD")), (Programs{Program::Spark3d, Program::SparkBuild})); // Instructor refuses drawings.
    EXPECT_EQ(ProgramsFor(QStringLiteral("Pump.step")), (Programs{Program::Spark3d, Program::SparkBuild, Program::Instructor}));
    EXPECT_EQ(ProgramsFor(QStringLiteral("House.ifc")), (Programs{Program::SparkBuild, Program::Spark3d})); // For buildings first
    EXPECT_EQ(ProgramsFor(QStringLiteral("Pump.stl")), (Programs{Program::Spark3d, Program::SparkBuild}));
    for (const auto* other : {"setup.exe", "run.bat", "notes.pdf", "README", "Pump.SPARK.exe"}) {
        EXPECT_TRUE(ProgramsFor(QString::fromLatin1(other)).empty()) << other;
    }
    for (const auto& format : spark3d::io::FileFormats()) {
        for (const auto ending : format.endings) {
            const auto programs = ProgramsFor(QStringLiteral("Part.") + QString::fromUtf8(ending.data(), static_cast<qsizetype>(ending.size())));
            ASSERT_FALSE(programs.empty()) << ending;
            EXPECT_EQ(programs.front(), Program::Spark3d) << ending;
        }
    }
}

TEST(VaultProgramsTest, ReadsTheCommandOfAFileType) {
    EXPECT_EQ(ProgramInCommand(QStringLiteral(R"("C:\My Programs\SparkDesigner.exe" "%1")")), QStringLiteral(R"(C:\My Programs\SparkDesigner.exe)"));
    EXPECT_EQ(ProgramInCommand(QStringLiteral(R"(C:\SparkDesigner.exe %1)")), QStringLiteral(R"(C:\SparkDesigner.exe)"));
    EXPECT_TRUE(ProgramInCommand({}).isEmpty());
    EXPECT_TRUE(ProgramInCommand(QStringLiteral("\"broken")).isEmpty());
}

TEST(VaultProgramsTest, FindsTheDesignerUnderItsNameAndTheOneBefore) {
    EXPECT_EQ(NameOf(Program::Spark3d), QStringLiteral("Spark Designer"));
    const auto names = FileNamesOf(Program::Spark3d);
    ASSERT_EQ(names.size(), 4);
    EXPECT_TRUE(names[0].startsWith(QStringLiteral("SparkDesigner")));
    EXPECT_TRUE(names[2].startsWith(QStringLiteral("SPARK") + QStringLiteral("3D")));
}

TEST(VaultProgramsTest, FindsTheProgramForInstructionsUnderItsNameAndTheOneBefore) {
    EXPECT_EQ(NameOf(Program::Instructor), QStringLiteral("Spark Assembler"));
    const auto names = FileNamesOf(Program::Instructor);
    ASSERT_EQ(names.size(), 4);
    EXPECT_TRUE(names[0].startsWith(QStringLiteral("SparkAssemblerAuthor")));
    EXPECT_TRUE(names[1].startsWith(QStringLiteral("SparkAssemblerOperator")));
    EXPECT_TRUE(names[2].startsWith(QStringLiteral("InstructorAuthor")));
}

#ifdef Q_OS_LINUX
TEST(VaultProgramsTest, FindsTheAppImageThatTheMenuStarts) {
    const QTemporaryDir home;
    const QString program = home.filePath(QStringLiteral("Spark Designer new.AppImage"));
    Write(program, "x", true);
    Write(home.filePath(QStringLiteral("applications/spark-designer.desktop")), "[Desktop Entry]\nExec=\"" + program.toUtf8() + "\" %f\n");
    const QByteArray before = qgetenv("XDG_DATA_HOME");
    qputenv("XDG_DATA_HOME", home.path().toUtf8());
    const QString found = FindProgram(Program::Spark3d);
    QFile::remove(program);
    const QString afterwards = FindProgram(Program::Spark3d);
    before.isNull() ? qunsetenv("XDG_DATA_HOME") : qputenv("XDG_DATA_HOME", before);
    if (!afterwards.isEmpty()) {
        GTEST_SKIP() << "Spark Designer is installed here, and comes first";
    }
    EXPECT_EQ(found, program);
}
#endif

/// The file manager, which must open no real window here.
class Folders final : public QTextBrowser {
public:
    Folders() { QDesktopServices::setUrlHandler(QStringLiteral("file"), this, "setSource"); }
    ~Folders() override { QDesktopServices::unsetUrlHandler(QStringLiteral("file")); }
    QUrl shown;

protected:
    void doSetSource(const QUrl& place, QTextDocument::ResourceType) override { shown = place; }
};

class VaultAppTest : public testing::Test {
protected:
    VaultAppTest() {
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, In("settings"));
        spark3d::ui::desktop::Settings().clear();
        const fs::path place(In("server vault").toStdU16String());
        pdm::Vault::Create(place, "Workshop", "ada", "correct horse");
        server = std::make_unique<pdm::VaultServer>(place);
        server->Listen(0, false);
        window = std::make_unique<VaultWindow>([this](const QString& program, const QString& file) {
            started.emplace_back(program, QDir::fromNativeSeparators(file)); // StartProgram turns them for Windows.
            return starts;
        });
        window->show();
    }

    QString In(const char* name) const { return folder.filePath(QString::fromLatin1(name)); }
    QToolButton* Button(const char* name) { return window->findChild<QToolButton*>(QString::fromLatin1(name)); }
    QString Error() {
        const auto* label = window->findChild<QLabel*>(QStringLiteral("errorLabel"));
        return label->isHidden() ? QString() : label->text();
    }
    void Settle() { ASSERT_TRUE(QTest::qWaitFor([this]() { return window->Page().IsIdle(); }, 20000)) << Error().toStdString(); }

    /// Hands the dialog with this name to `use` once it is open.
    void Next(const char* name, std::function<void(QDialog&)> use, int tries = 1000) {
        QTimer::singleShot(10, window.get(), [this, name, use = std::move(use), tries]() {
            auto* open = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (open && open->objectName() == QLatin1String(name)) {
                use(*open);
            } else if (tries > 0) {
                Next(name, use, tries - 1);
            } else {
                ADD_FAILURE() << name << " did not open. " << Error().toStdString();
            }
        });
    }

    void Connect() {
        Next("pdmConnectDialog", [this](QDialog& dialog) {
            const auto type = [&dialog](const char* field, const QString& text) { dialog.findChild<QLineEdit*>(QLatin1String(field))->setText(text); };
            type("pdmServer", QStringLiteral("127.0.0.1:%1").arg(server->Port()));
            type("pdmUser", QStringLiteral("ada"));
            type("pdmPassword", QStringLiteral("correct horse"));
            type("pdmFolder", In("copies"));
            Next("pdmFingerprint", [](QDialog& box) { dynamic_cast<QMessageBox&>(box).button(QMessageBox::Yes)->click(); });
            dialog.accept();
        });
        Button("pdmConnectButton")->click();
        ASSERT_TRUE(QTest::qWaitFor([this]() { return window->Page().IsConnected() && window->Page().IsIdle(); }, 20000)) << Error().toStdString();
    }

    /// Puts files into the vault, as someone on another computer does.
    void Fill(const std::vector<QString>& names) {
        pdm::Commit commit;
        for (const auto& name : names) {
            const QByteArray text = "contents of " + name.toUtf8();
            pdm::CommitItem item;
            item.path = name.toStdString();
            item.content = QCryptographicHash::hash(text, QCryptographicHash::Sha256).toHex().toStdString();
            const fs::path upload = server->Files().IncomingFolder() / "upload";
            Write(QString::fromStdU16String(upload.u16string()), text);
            server->Files().AcceptContent(upload, item.content);
            commit.items.push_back(std::move(item));
        }
        static_cast<void>(server->Files().CommitFiles({"ada", pdm::Role::Administrator}, commit));
    }

    void Select(const char* name) {
        auto* table = window->findChild<QTableWidget*>(QStringLiteral("pdmTable"));
        const auto found = table->findItems(QString::fromLatin1(name), Qt::MatchExactly);
        ASSERT_FALSE(found.isEmpty()) << name;
        table->selectRow(found.front()->row());
        Settle();
    }
    /// Makes a program that is only a file, and lets the window find it.
    QString Install(Program program) {
        const QString path = In("programs/") + FileNamesOf(program).front();
        Write(path, "a program", true);
        RememberProgram(program, path);
        return path;
    }

    QTemporaryDir folder;
    std::unique_ptr<pdm::VaultServer> server;
    std::vector<std::pair<QString, QString>> started;
    bool starts = true;
    std::unique_ptr<VaultWindow> window;
};

TEST_F(VaultAppTest, HasOnlyCommandsThatNeedNoOpenDocument) {
    for (const auto* name : {"pdmAddDocumentButton", "pdmPlaceButton", "pdmShareViewButton"}) {
        EXPECT_EQ(Button(name), nullptr) << name;
    }
    ASSERT_NE(Button("pdmCheckOutButton"), nullptr);
    EXPECT_TRUE(Button("pdmConnectButton")->isEnabled());
    EXPECT_FALSE(Button("pdmOpenButton")->isEnabled());
    EXPECT_FALSE(Button("openInInstructorButton")->isEnabled());
}

TEST_F(VaultAppTest, EveryButtonIsDescribed) {
    int buttons = 0;
    for (const auto* button : window->findChildren<QToolButton*>()) {
        if (!button->icon().isNull() && !button->objectName().isEmpty() && button->metaObject() == &QToolButton::staticMetaObject) { // Folded panels have no name.
            EXPECT_NE(spark3d::ui::help::Manual::Instance().Find(button->objectName()), nullptr)
                << button->objectName().toStdString() << " / " << button->text().toStdString();
            ++buttons;
        }
    }
    EXPECT_GT(buttons, 30);
    EXPECT_NE(spark3d::ui::help::Manual::Instance().Find(QStringLiteral("spark-vault-app")), nullptr);
}

QString TextOf(const QString& path) {
    QFile file(path);
    EXPECT_TRUE(file.open(QIODevice::ReadOnly | QIODevice::Text)) << path.toStdString();
    return QString::fromUtf8(file.readAll());
}

TEST_F(VaultAppTest, HasAManualOfItsOwn) {
    const auto& manual = spark3d::ui::help::Manual::Instance();
    ASSERT_GT(manual.Topics().size(), 60);
    EXPECT_EQ(manual.Topics().front().title, QStringLiteral("Spark Vault user manual"));
    std::set<QString> ids;
    for (const auto& topic : manual.Topics()) {
        for (const auto& id : topic.ids) {
            EXPECT_TRUE(ids.insert(id).second) << id.toStdString() << " is used twice";
        }
        if (topic.level == 4) {
            EXPECT_LE(topic.summary.size(), 160) << topic.title.toStdString();
            EXPECT_FALSE(spark3d::ui::icons::FindIcon(topic.icon).isEmpty()) << topic.title.toStdString();
        }
    }
    const QString text = manual.Markdown();
    EXPECT_FALSE(text.contains(QRegularExpression(QStringLiteral("\\{(app|instructor|either|include|key)"))));
    EXPECT_TRUE(text.contains(QStringLiteral("Spark Vault signs in to Google Drive itself.")));
    EXPECT_EQ(manual.Find(QStringLiteral("extrudeButton")), nullptr); // It is not the manual of SPARK3D.
    // Every link that was written for it leads somewhere. Those in the chapters from the other manual can become words.
    static const QRegularExpression kLink(QStringLiteral("\\]\\(([^)]+)\\)"));
    for (const auto& page : {text, TextOf(QStringLiteral(":/spark3d/ui/help/vault_manual.md"))}) {
        for (auto it = kLink.globalMatch(page); it.hasNext();) {
            const QString target = it.next().captured(1);
            if (target.startsWith(QLatin1Char('#'))) {
                EXPECT_NE(manual.Find(target.sliced(1)), nullptr) << target.toStdString();
            } else if (!target.startsWith(QStringLiteral("https://"))) {
                EXPECT_TRUE(QFile::exists(QStringLiteral(":/spark3d/ui/help/") + target)) << target.toStdString();
            }
        }
    }
    // No command of the vault is missing, except those for an open document.
    static const QRegularExpression kCommand(QStringLiteral("^#### .*\\{#(pdm\\w+Button)\\b"), QRegularExpression::MultilineOption);
    int commands = 0;
    for (auto it = kCommand.globalMatch(TextOf(QStringLiteral(":/spark3d/ui/help/manual.md"))); it.hasNext(); ++commands) {
        const QString id = it.next().captured(1);
        if (id != QLatin1String("pdmAddDocumentButton") && id != QLatin1String("pdmPlaceButton") && id != QLatin1String("pdmShareViewButton")) {
            EXPECT_NE(manual.Find(id), nullptr) << id.toStdString() << " is missing in vault_manual.md";
        }
    }
    EXPECT_GT(commands, 30);
}

TEST_F(VaultAppTest, OpensItsManualAndAbout) {
    const auto shown = [](const char* name) -> QWidget* {
        for (auto* widget : QApplication::topLevelWidgets()) {
            if (widget->isVisible() && widget->objectName() == QLatin1String(name)) {
                return widget;
            }
        }
        return nullptr;
    };
    const QString pictures = qEnvironmentVariable("SPARK3D_TEST_PICTURES");
    Button("vaultManualButton")->click();
    auto* manual = qobject_cast<spark3d::ui::help::ManualWindow*>(shown("manualWindow"));
    ASSERT_NE(manual, nullptr);
    EXPECT_EQ(manual->windowTitle(), QStringLiteral("Spark Vault User Manual"));
    EXPECT_EQ(manual->CurrentTopic(), QStringLiteral("start"));
    QTest::qWait(100);
    if (!pictures.isEmpty()) {
        manual->grab().save(pictures + QStringLiteral("/vault-manual.png"));
    }
    auto* split = manual->findChild<QSplitter*>(QStringLiteral("manualSplit"));
    EXPECT_EQ(split->orientation(), Qt::Horizontal);
    manual->resize(400, 800); // A phone
    QTest::qWait(100);
    EXPECT_EQ(split->orientation(), Qt::Vertical);
    if (!pictures.isEmpty()) {
        manual->grab().save(pictures + QStringLiteral("/vault-manual-phone.png"));
    }
    manual->close();

    Button("vaultAboutButton")->click();
    auto* about = shown("aboutWindow");
    ASSERT_NE(about, nullptr);
    EXPECT_EQ(about->windowTitle(), QStringLiteral("About Spark Vault"));
    const QString text = about->findChild<QTextBrowser*>(QStringLiteral("aboutText"))->toPlainText();
    for (const auto* there : {"Open source software in Spark Vault", "Open CASCADE Technology", "Qt 6", "SQLite", "OpenSSL", "VTK", "FreeType"}) {
        EXPECT_TRUE(text.contains(QLatin1String(there))) << there;
    }
    // The packages at the end are those of the whole build, and the window says so. A build without vcpkg has none.
    const qsizetype packages = text.lastIndexOf(QStringLiteral("\nAll packages\n"));
    EXPECT_TRUE(packages < 0 || text.sliced(packages).contains(QStringLiteral("Some of them are only in Spark Designer")));
    const QString software = text.first(packages < 0 ? text.size() : packages);
    for (const auto* absent : {"whisper.cpp", "OpenFOAM", "JSBSim", "Chrono", "GoogleTest", "Peregrine", "In Spark Vault\n"}) {
        EXPECT_FALSE(software.contains(QLatin1String(absent))) << absent;
    }
    if (!pictures.isEmpty()) {
        about->grab().save(pictures + QStringLiteral("/vault-about.png"));
    }
    about->close();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
}

/// Each name that THIRD_PARTY_NOTICES.md lists for Spark Vault is in one of its tables.
TEST_F(VaultAppTest, NamesOnlySoftwareThatIsListed) {
    ASSERT_FALSE(spark3d::ui::help::AboutMarkdown().isEmpty()); // Loads the texts
    const QString notices = TextOf(QStringLiteral(":/spark3d/about/THIRD_PARTY_NOTICES.md"));
    const auto names = notices.section(QLatin1Char('\n'), -1, -1, QString::SectionSkipEmpty).split(QLatin1Char(';'));
    EXPECT_GT(names.size(), 20);
    for (const auto& name : names) {
        EXPECT_TRUE(notices.contains(QStringLiteral("\n| ") + name.trimmed())) << name.toStdString();
    }
}

TEST_F(VaultAppTest, OpensFilesInBothPrograms) {
    Fill({QStringLiteral("Pump.SPARK"), QStringLiteral("Pump.winst"), QStringLiteral("Pump.stl")});
    Connect();
    const QString spark3d = Install(Program::Spark3d);
    const QString instructor = Install(Program::Instructor);
    const auto copy = [this](const char* name) { return In("copies/Workshop/") + QString::fromLatin1(name); };
    const auto run = [this](const char* button) {
        started.clear();
        Button(button)->click();
        Settle();
    };
    Select("Pump.SPARK");
    run("pdmOpenButton");
    EXPECT_EQ(started, (decltype(started){{spark3d, copy("Pump.SPARK")}})) << Error().toStdString();
    EXPECT_TRUE(QFile::exists(copy("Pump.SPARK")));
    run("openInInstructorButton");
    EXPECT_EQ(started, (decltype(started){{instructor, copy("Pump.SPARK")}}));

    Select("Pump.winst");
    run("pdmOpenButton");
    EXPECT_EQ(started, (decltype(started){{instructor, copy("Pump.winst")}}));
    run("openInSpark3dButton");
    EXPECT_TRUE(started.empty());
    EXPECT_EQ(Error(), QStringLiteral("Spark Designer cannot open Pump.winst."));

    Select("Pump.stl");
    run("openInInstructorButton");
    EXPECT_TRUE(started.empty());
    starts = false;
    run("pdmOpenButton");
    EXPECT_TRUE(Error().startsWith(QStringLiteral("Spark Designer did not start"))) << Error().toStdString();
}

TEST_F(VaultAppTest, NeverStartsAnUnknownFile) {
    Folders folders;
    Fill({QStringLiteral("setup.exe")});
    Connect();
    Install(Program::Spark3d);
    Select("setup.exe");
    Button("pdmOpenButton")->click();
    Settle();
    EXPECT_TRUE(started.empty());
    EXPECT_EQ(QFileInfo(folders.shown.toLocalFile()), QFileInfo(In("copies/Workshop")));
    EXPECT_TRUE(window->statusBar()->currentMessage().contains(QStringLiteral("setup.exe")));
}

TEST_F(VaultAppTest, AsksWhereAMissingProgramIs) {
    if (!FindProgram(Program::Instructor).isEmpty()) {
        GTEST_SKIP() << "Instructor is installed here";
    }
    Fill({QStringLiteral("Pump.winst")});
    Connect();
    Select("Pump.winst");
    Next("programMissing", [](QDialog& box) {
        EXPECT_NE(box.findChild<QPushButton*>(QStringLiteral("findProgram")), nullptr);
        EXPECT_TRUE(dynamic_cast<QMessageBox&>(box).text().startsWith(QStringLiteral("Spark Assembler")));
        box.reject();
    });
    Button("pdmOpenButton")->click();
    Settle();
    EXPECT_TRUE(started.empty());
    const QString path = Install(Program::Instructor);
    EXPECT_EQ(FindProgram(Program::Instructor), path);
    QFile::remove(path); // It was uninstalled.
    EXPECT_TRUE(FindProgram(Program::Instructor).isEmpty());
}

TEST_F(VaultAppTest, SearchesWhileAWordIsUnfinished) {
    Fill({"Bracket.step", "Shaft.step"});
    ASSERT_NO_FATAL_FAILURE(Connect());
    auto* table = window->findChild<QTableWidget*>(QStringLiteral("pdmTable"));
    ASSERT_EQ(table->rowCount(), 2);
    auto* search = window->findChild<QLineEdit*>(QStringLiteral("pdmSearch"));
    search->setFocus();
    QInputMethodEvent typed(QStringLiteral("shaf"), {}); // Android's keyboard underlines the word and keeps it.
    QApplication::sendEvent(search, &typed);
    EXPECT_TRUE(search->text().isEmpty());
    ASSERT_TRUE(QTest::qWaitFor([table]() { return table->rowCount() == 1; }, 20000));
    EXPECT_EQ(table->item(0, 0)->text(), "Shaft.step");
    QInputMethodEvent none;
    QApplication::sendEvent(search, &none);
    EXPECT_TRUE(QTest::qWaitFor([table]() { return table->rowCount() == 2; }, 20000));
}

TEST_F(VaultAppTest, AMessageMovesNoRowOfTheList) {
    Fill({"Bracket.step"});
    ASSERT_NO_FATAL_FAILURE(Connect());
    const auto* table = window->findChild<QTableWidget*>(QStringLiteral("pdmTable"));
    const QPoint before = table->mapTo(window.get(), QPoint());
    emit window->Page().Refused(QStringLiteral("This is not possible."));
    QTest::qWait(50);
    EXPECT_EQ(Error(), "This is not possible.");
    EXPECT_EQ(table->mapTo(window.get(), QPoint()), before);
}

/// Listens in a thread of its own, as another program does.
class Listening {
public:
    Listening(const QString& program, const QString& place, bool takes) {
        thread_.start();
        context_.moveToThread(&thread_);
        QMetaObject::invokeMethod(&context_, [&]() {
            listener_ = new ui::desktop::OpenListener(program, [this, takes](const QString& file) {
                files.append(file);
                return takes;
            }, nullptr, place);
            listener_->Listen();
            isListening = listener_->IsListening();
        }, Qt::BlockingQueuedConnection);
    }
    ~Listening() {
        QMetaObject::invokeMethod(&context_, [this]() { delete listener_; }, Qt::BlockingQueuedConnection);
        thread_.quit();
        thread_.wait();
    }
    QStringList files; // Read it only after an answer.
    bool isListening = false;

private:
    QThread thread_;
    QObject context_;
    ui::desktop::OpenListener* listener_ = nullptr;
};

TEST(OpenHandoverTest, AFileGoesToTheOpenWindow) {
    using ui::desktop::OpenInRunning;
    const QTemporaryDir folder;
    const QString program = folder.filePath(QStringLiteral("Spark Designer"));
    const QString other = folder.filePath(QStringLiteral("older"));
    const QString file = folder.filePath(QStringLiteral("M\u00fchle 1.SPARK"));
    for (const auto& path : {program, other, file}) {
        Write(path, "contents");
    }
    const QString place = QStringLiteral("spark3d-test-%1").arg(QCoreApplication::applicationPid());
    EXPECT_FALSE(OpenInRunning(program, file, place)) << "No window is open";
    {
        const Listening window(program, place, true);
        ASSERT_TRUE(window.isListening);
        EXPECT_TRUE(OpenInRunning(program, file, place));
        EXPECT_EQ(window.files, QStringList{file});
        EXPECT_FALSE(OpenInRunning(other, file, place)) << "Another version is wanted";
        EXPECT_FALSE(OpenInRunning(program, folder.filePath(QStringLiteral("missing.SPARK")), place));
        EXPECT_EQ(window.files.size(), 1);
        EXPECT_FALSE(Listening(program, place, true).isListening) << "The first window goes on";
        EXPECT_TRUE(OpenInRunning(program, file, place));
    }
    const Listening busy(program, place, false);
    ASSERT_TRUE(busy.isListening);
    EXPECT_FALSE(OpenInRunning(program, file, place));
}

TEST_F(VaultAppTest, KeepsTheThemeOfSpark3d) {
    Button("darkThemeButton")->click();
    EXPECT_TRUE(spark3d::ui::desktop::Settings().value(QStringLiteral("darkTheme")).toBool());
    Button("blueprintThemeButton")->click();
    EXPECT_EQ(spark3d::ui::desktop::Settings().value(QStringLiteral("theme")).toString(), QStringLiteral("blueprint"));
    Button("lightThemeButton")->click();
    EXPECT_FALSE(spark3d::ui::desktop::Settings().value(QStringLiteral("darkTheme")).toBool());
}

} // namespace

int main(int argc, char** argv) {
    testing::InitGoogleTest(&argc, argv);
    if (GTEST_FLAG_GET(list_tests)) {
        return RUN_ALL_TESTS();
    }
    qputenv("QT_QPA_PLATFORM", "offscreen");
#if defined(Q_OS_WIN)
    // Without this folder the offscreen platform has no fonts there.
    if (!qEnvironmentVariableIsSet("QT_QPA_FONTDIR")) {
        qputenv("QT_QPA_FONTDIR", qgetenv("WINDIR") + "/Fonts");
    }
#endif
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication app(argc, argv);
    return RUN_ALL_TESTS();
}
