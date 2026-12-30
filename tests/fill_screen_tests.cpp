#include "spark3d/ui/tablet/fill_screen.hpp"

#include <gtest/gtest.h>

#include <QScreen>
#include <QTest>
#include <QWidget>
#include <QWindow>

using spark3d::ui::tablet::FillScreen;

namespace {

/// The size of the window before the screen was turned
void PutOldSizeBack(QWidget& window) {
    const QRect place = window.screen()->availableGeometry();
    window.windowHandle()->setGeometry({place.topLeft(), place.size() / 2});
}

} // namespace

TEST(FillScreenTest, AWindowWithTheSizeFromBeforeATurnFillsTheScreen) {
    QWidget window;
    window.showMaximized();
    ASSERT_TRUE(QTest::qWaitForWindowExposed(&window));
    const QRect place = window.screen()->availableGeometry();
    PutOldSizeBack(window);
    if (window.windowHandle()->size() != place.size() / 2) {
        // Qt's offscreen display, which these tests use on Windows, never resizes a maximized window.
        GTEST_SKIP() << "needs a display that resizes maximized windows, as Android does";
    }
    ASSERT_TRUE(window.isMaximized());

    const FillScreen fill(window); // The turn came while the window opened.
    EXPECT_TRUE(QTest::qWaitFor([&]() { return window.windowHandle()->geometry() == place && window.size() == place.size(); }));

    PutOldSizeBack(window);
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
