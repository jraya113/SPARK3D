#include "spark3d/document/document_session.hpp"
#include "spark3d/ui/tablet/tablet_workspace.hpp"

#include <gtest/gtest.h>

#include <QApplication>
#include <QFile>
#include <QQuickWidget>
#include <QQuickWindow>
#include <QSGRendererInterface>

namespace {

// The QML files are compiled into a static library, so they are only reachable when the
// workspace registers them itself.
TEST(TabletWorkspaceTest, RegistersItsQmlResources) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QQuickWindow::setGraphicsApi(QSGRendererInterface::Software);
    int argc = 1;
    char name[] = "spark3d_tablet_workspace_tests";
    char* argv[] = {name, nullptr};
    QApplication app(argc, argv);

    spark3d::document::DocumentSession session;
    spark3d::ui::tablet::TabletWorkspace workspace(session);

    EXPECT_TRUE(QFile::exists(QStringLiteral(":/spark3d/ui/tablet/qml/TabletOverlay.qml")));

    const auto* overlay = workspace.findChild<QQuickWidget*>();
    ASSERT_NE(overlay, nullptr);
    EXPECT_NE(overlay->status(), QQuickWidget::Error);
}

} // namespace
