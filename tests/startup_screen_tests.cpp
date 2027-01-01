// The picture that shows while a program starts.
#include "spark3d/ui/help/program.hpp"
#include "spark3d/ui/help/startup_screen.hpp"

#include <gtest/gtest.h>

#include <QApplication>
#include <QDialog>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QImage>
#include <QMouseEvent>
#include <QSettings>
#include <QTemporaryDir>
#include <QTimer>
#include <QWidget>

using namespace std::chrono_literals;
namespace help = spark3d::ui::help;
using help::StartupScreen;

namespace {

void Wait(std::chrono::milliseconds time) {
    QEventLoop loop;
    QTimer::singleShot(time, &loop, &QEventLoop::quit);
    loop.exec();
}

/// How many pixels of the area differ between two pictures of the same size.
int Differences(const QImage& a, const QImage& b, const QRect& area) {
    int count = 0;
    for (int y = area.top(); y <= area.bottom(); ++y) {
        for (int x = area.left(); x <= area.right(); ++x) {
            count += a.pixel(x, y) != b.pixel(x, y) ? 1 : 0;
        }
    }
    return count;
}

QImage Shown(StartupScreen& screen, const QString& version) {
    QCoreApplication::setApplicationVersion(version);
    return screen.grab().toImage();
}

class StartupScreenTest : public ::testing::Test {
protected:
    void SetUp() override {
        ASSERT_TRUE(folder_.isValid());
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, folder_.path());
        help::SetProgram(help::Program::Spark3d);
        QCoreApplication::setApplicationVersion(QStringLiteral("1.2.3"));
    }
    void TearDown() override { help::SetProgram(help::Program::Spark3d); }

    QTemporaryDir folder_;
};

TEST_F(StartupScreenTest, EveryPictureIsThereAndSharp) {
    for (const auto program : {help::Program::Spark3d, help::Program::SparkVault}) {
        help::SetProgram(program);
        const QStringList pictures = help::StartupPictures();
        ASSERT_FALSE(pictures.isEmpty());
        for (const QString& name : pictures) {
            EXPECT_EQ(QImage(name).size(), QSize(1640, 960)) << name.toStdString();
        }
    }
}

TEST_F(StartupScreenTest, EachStartShowsTheNextPicture) {
    const QStringList pictures = help::StartupPictures();
    ASSERT_GT(pictures.size(), 2);
    QStringList shown;
    for (qsizetype i = 0; i < pictures.size(); ++i) {
        shown << help::NextStartupPicture();
    }
    EXPECT_EQ(shown, pictures);
    EXPECT_EQ(help::NextStartupPicture(), pictures.front());
}

TEST_F(StartupScreenTest, AWrongSettingStartsFromTheFirstPicture) {
    for (const char* wrong : {"-3", "99", "text"}) {
        QSettings(QSettings::IniFormat, QSettings::UserScope, QStringLiteral("SPARK3D"), QStringLiteral("Desktop"))
            .setValue(QStringLiteral("startup/picture"), QString::fromLatin1(wrong));
        EXPECT_EQ(help::NextStartupPicture(), help::StartupPictures().front()) << wrong;
    }
}

TEST_F(StartupScreenTest, SparkVaultHasItsOwnPicture) {
    const QStringList designer = help::StartupPictures();
    help::SetProgram(help::Program::SparkVault);
    EXPECT_FALSE(designer.contains(help::NextStartupPicture()));
}

TEST_F(StartupScreenTest, ShowsTheVersionBelowTheName) {
    StartupScreen screen(help::StartupPictures().front());
    EXPECT_EQ(screen.size(), QSize(820, 480));
    EXPECT_TRUE(screen.accessibleName().contains(QStringLiteral("1.2.3")));
    const QImage none = Shown(screen, QString());
    const QRect blue(30, 305, 270, 45);
    for (const char* version : {"1.2.3", "0.8.0-review.123 with a very long name of a test version"}) {
        const QImage with = Shown(screen, QString::fromLatin1(version));
        const int inside = Differences(none, with, blue);
        EXPECT_GT(inside, 30) << version;
        EXPECT_EQ(Differences(none, with, with.rect()), inside) << "the version leaves its place: " << version;
    }
}

TEST_F(StartupScreenTest, DoesNotHoldUpTheStart) {
    StartupScreen screen(help::StartupPictures().front());
    QElapsedTimer timer;
    timer.start();
    screen.Appear();
    EXPECT_TRUE(screen.isVisible());
    EXPECT_LT(timer.elapsed(), 700) << "a splash screen of Qt waits a whole second";
}

TEST_F(StartupScreenTest, LeavesWhenItsTimeIsOver) {
    StartupScreen screen(help::StartupPictures().front(), 300ms);
    screen.Appear();
    EXPECT_TRUE(screen.isVisible());
    QWidget window;
    window.show();
    QElapsedTimer timer;
    timer.start();
    screen.LeaveAfter(window);
    EXPECT_LT(timer.elapsed(), 200) << "the program has to wait for the picture";
    Wait(50ms);
    EXPECT_TRUE(screen.isVisible());
    Wait(500ms);
    EXPECT_FALSE(screen.isVisible());
    EXPECT_TRUE(window.isVisible());
}

TEST_F(StartupScreenTest, LeavesAtOnceAfterASlowStart) {
    StartupScreen screen(help::StartupPictures().front(), 50ms);
    screen.Appear();
    Wait(100ms);
    QWidget window;
    window.show();
    screen.LeaveAfter(window);
    Wait(20ms);
    EXPECT_FALSE(screen.isVisible());
}

TEST_F(StartupScreenTest, AClickInTheWindowSendsItAway) {
    StartupScreen screen(help::StartupPictures().front(), 60s);
    screen.Appear();
    QWidget window;
    window.show();
    screen.LeaveAfter(window);
    QMouseEvent press(QEvent::MouseButtonPress, QPointF(5, 5), window.mapToGlobal(QPointF(5, 5)), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&window, &press);
    EXPECT_FALSE(screen.isVisible());
}

TEST_F(StartupScreenTest, NeverCoversADialog) {
    StartupScreen screen(help::StartupPictures().front(), 60s);
    screen.Appear();
    QWidget window;
    window.show();
    screen.LeaveAfter(window);
    QDialog question(&window);
    question.open();
    EXPECT_FALSE(screen.isVisible());
}

TEST_F(StartupScreenTest, NeverCoversAQuestionDuringTheStart) {
    StartupScreen screen(help::StartupPictures().front(), 60s);
    screen.Appear();
    QDialog question;
    question.open();
    EXPECT_FALSE(screen.isVisible());
    QWidget window;
    window.show();
    screen.LeaveAfter(window);
    EXPECT_FALSE(screen.isVisible());
}

TEST_F(StartupScreenTest, GoesWithTheWindow) {
    StartupScreen screen(help::StartupPictures().front(), 60s);
    screen.Appear();
    QWidget window;
    window.show();
    screen.LeaveAfter(window);
    window.close();
    EXPECT_FALSE(screen.isVisible());
    EXPECT_FALSE(screen.testAttribute(Qt::WA_QuitOnClose));
}

TEST_F(StartupScreenTest, AMissingPictureShowsNothing) {
    StartupScreen screen(QStringLiteral(":/not-there.jpg"));
    screen.Appear();
    QWidget window;
    window.show();
    screen.LeaveAfter(window);
    EXPECT_FALSE(screen.isVisible());
}

} // namespace

int main(int argc, char** argv) {
    ::testing::InitGoogleTest(&argc, argv);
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
    const QApplication app(argc, argv);
    return RUN_ALL_TESTS();
}
