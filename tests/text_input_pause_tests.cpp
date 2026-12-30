#include "spark3d/ui/tablet/text_input_pause.hpp"

#include <gtest/gtest.h>

#include <QApplication>
#include <QLineEdit>
#include <QTest>
#include <QVBoxLayout>
#include <QWindow>

using spark3d::ui::tablet::TextInputPause;

namespace {

class TextInputPauseTest : public ::testing::Test {
protected:
    TextInputPauseTest() {
        auto* column = new QVBoxLayout(&window);
        column->addWidget(&first);
        column->addWidget(&second);
        window.show();
        window.activateWindow();
        first.setFocus();
        QObject::connect(qApp, &QGuiApplication::focusObjectChanged, &window, [this](QObject* focus) { told = focus; });
    }

    static void Become(Qt::ApplicationState state) { emit qApp->applicationStateChanged(state); }

    QWidget window;
    QLineEdit first;
    QLineEdit second;
    QObject* told = nullptr; // What the keyboard works with
};

} // namespace

TEST_F(TextInputPauseTest, TheKeyboardGetsNoFieldUntilTheWindowsAreDrawnAgain) {
    ASSERT_TRUE(QTest::qWaitForWindowActive(&window));
    const TextInputPause pause(*qApp);
    second.setFocus();
    ASSERT_EQ(told, &second);

    Become(Qt::ApplicationInactive);
    EXPECT_EQ(told, nullptr);
    Become(Qt::ApplicationSuspended);
    first.setFocus(); // Also not when the focus moves meanwhile
    EXPECT_EQ(told, nullptr);

    Become(Qt::ApplicationActive);
    EXPECT_EQ(told, nullptr) << "The windows are not drawn yet";
    EXPECT_TRUE(QTest::qWaitFor([this]() { return told == &first; }, 5000));
    second.setFocus();
    EXPECT_EQ(told, &second);
}

TEST_F(TextInputPauseTest, ItStaysPausedWhenTheAppLeavesAgainAtOnce) {
    ASSERT_TRUE(QTest::qWaitForWindowActive(&window));
    const TextInputPause pause(*qApp);
    Become(Qt::ApplicationSuspended);
    Become(Qt::ApplicationActive);
    Become(Qt::ApplicationInactive);
    QTest::qWait(800);
    EXPECT_EQ(told, nullptr);
}

// The keyboard would ask for the text of the new window while Qt makes its surface.
TEST_F(TextInputPauseTest, ANewWindowIsDrawnBeforeTheKeyboardGetsItsField) {
    ASSERT_TRUE(QTest::qWaitForWindowActive(&window));
    const TextInputPause pause(*qApp);
    second.setFocus();
    ASSERT_EQ(told, &second);

    QWidget script;
    script.setAttribute(Qt::WA_ShowWithoutActivating); // Windows would move the focus inside show().
    auto* column = new QVBoxLayout(&script);
    auto* text = new QLineEdit(&script);
    column->addWidget(text);
    text->setFocus();
    script.show();
    EXPECT_EQ(told, nullptr);
    script.activateWindow();
    ASSERT_TRUE(QTest::qWaitForWindowActive(&script));
    EXPECT_TRUE(QTest::qWaitFor([&]() { return told == text; }, 5000));

    // It keeps its surface while it is hidden.
    window.activateWindow(); // First, because Windows calls the app inactive when its active window goes.
    ASSERT_TRUE(QTest::qWaitForWindowActive(&window));
    script.hide();
    ASSERT_TRUE(QTest::qWaitFor([this]() { return told == &second; }, 5000));
    script.show();
    EXPECT_EQ(told, &second);
}

TEST_F(TextInputPauseTest, AWindowThatIsDrawnLateStillKeepsTheKeyboardAway) {
    ASSERT_TRUE(QTest::qWaitForWindowActive(&window));
    const TextInputPause pause(*qApp);
    second.setFocus();
    QWindow late;
    late.setFlag(Qt::WindowDoesNotAcceptFocus);
    QEvent opened(QEvent::Show);
    QApplication::sendEvent(&late, &opened);
    QTest::qWait(1000);
    EXPECT_EQ(told, nullptr) << "opened, but not drawn yet";
    late.show();
    window.activateWindow(); // Without a real screen, Qt gives the new window the focus although it doesn't want it.
    EXPECT_TRUE(QTest::qWaitFor([this]() { return told == &second; }, 1500));
}

TEST_F(TextInputPauseTest, AListInterruptsTypingOnlyForAMoment) {
    ASSERT_TRUE(QTest::qWaitForWindowActive(&window));
    const TextInputPause pause(*qApp);
    second.setFocus();

    QWidget list(&window, Qt::ToolTip);
    list.show();
    EXPECT_EQ(told, nullptr);
    EXPECT_TRUE(QTest::qWaitFor([this]() { return told == &second; }, 400));
}

TEST_F(TextInputPauseTest, AWindowThatOpensInTheBackgroundDoesNotEndThePause) {
    ASSERT_TRUE(QTest::qWaitForWindowActive(&window));
    const TextInputPause pause(*qApp);
    Become(Qt::ApplicationSuspended);
    QWidget list(&window, Qt::ToolTip);
    list.show();
    QTest::qWait(800);
    EXPECT_EQ(told, nullptr);
}

TEST(RunWithoutKeyboardTest, AnOpenKeyboardClosesFirst) {
    using spark3d::ui::tablet::RunWithoutKeyboard;
    QObject receiver;
    int runs = 0;
    RunWithoutKeyboard(&receiver, [&]() { ++runs; }, false);
    EXPECT_EQ(runs, 0);
    EXPECT_TRUE(QTest::qWaitFor([&]() { return runs == 1; }, 300));

    RunWithoutKeyboard(&receiver, [&]() { ++runs; }, true);
    QTest::qWait(400);
    EXPECT_EQ(runs, 1);
    EXPECT_TRUE(QTest::qWaitFor([&]() { return runs == 2; }, 5000));
}

TEST(RunWithoutKeyboardTest, NothingRunsForAReceiverThatIsGone) {
    int runs = 0;
    {
        QObject receiver;
        spark3d::ui::tablet::RunWithoutKeyboard(&receiver, [&]() { ++runs; }, true);
    }
    QTest::qWait(1000);
    EXPECT_EQ(runs, 0);
}
