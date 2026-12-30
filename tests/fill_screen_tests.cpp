#include "spark3d/ui/tablet/fill_screen.hpp"

#include <gtest/gtest.h>

#include <QEvent>
#include <QObject>
#include <QScreen>
#include <QTest>
#include <QWidget>
#include <QWindow>

using spark3d::ui::tablet::FillScreen;

namespace {

/// Lets the window get another size while it stays maximized, as on Android. Qt's screen for tests without a real one refuses
/// that for a maximized window. So its window gets the normal state, and the widget doesn't hear about it.
class SizeOfMaximized : public QObject {
public:
    explicit SizeOfMaximized(QWidget& window) {
        window.windowHandle()->installEventFilter(this);
        window.windowHandle()->setWindowState(Qt::WindowNoState);
    }

    bool eventFilter(QObject*, QEvent* event) override { return event->type() == QEvent::WindowStateChange; }
};

/// The size of the window before the screen was turned
void PutOldSizeBack(QWidget& window) {
    const QRect place = window.screen()->availableGeometry();
    window.windowHandle()->setGeometry({place.topLeft(), place.size() / 2});
}

} // namespace

TEST(FillScreenTest, AWindowWithTheSizeFromBeforeATurnFillsTheScreen) {
    QWidget window(nullptr, Qt::FramelessWindowHint); // Android has no frame either.
    window.showMaximized();
    ASSERT_TRUE(QTest::qWaitForWindowExposed(&window));
    const SizeOfMaximized sizes(window);
    const QRect place = window.screen()->availableGeometry();
    PutOldSizeBack(window);
    ASSERT_TRUE(window.isMaximized());
    ASSERT_TRUE(QTest::qWaitFor([&]() { return window.windowHandle()->size() == place.size() / 2; }));

    const FillScreen fill(window); // The turn came while the window opened.
    EXPECT_TRUE(QTest::qWaitFor([&]() { return window.windowHandle()->geometry() == place && window.size() == place.size(); }));

    PutOldSizeBack(window);
    ASSERT_TRUE(QTest::qWaitFor([&]() { return window.windowHandle()->size() == place.size() / 2; }));
    emit window.screen()->availableGeometryChanged(place);
    EXPECT_TRUE(QTest::qWaitFor([&]() { return window.windowHandle()->geometry() == place; }));
}

TEST(FillScreenTest, AWindowThatIsNotMaximizedKeepsItsSize) {
    QWidget window;
    window.resize(300, 200);
    window.show();
    ASSERT_TRUE(QTest::qWaitForWindowExposed(&window));
    const FillScreen fill(window);
    QTest::qWait(50);
    EXPECT_EQ(window.size(), QSize(300, 200));
}
