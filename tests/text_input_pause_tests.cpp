#include "spark3d/ui/tablet/text_input_pause.hpp"

#include <gtest/gtest.h>

#include <QApplication>
#include <QLineEdit>
#include <QTest>
#include <QVBoxLayout>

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
