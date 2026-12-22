#include "spark3d/document/document_session.hpp"
#include "spark3d/ui/tablet/tablet_workspace.hpp"

#include <gtest/gtest.h>

#include <QApplication>
#include <QFile>
#include <QQmlComponent>
#include <QQuickItem>
#include <QQuickWidget>
#include <QQuickWindow>
#include <QSGRendererInterface>

#include <memory>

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

    QQmlComponent component(overlay->engine());
    component.setData(R"(
        import QtQuick
        Row {
            Image { source: "image://spark-icons/tablet-light/extrude"; sourceSize: Qt.size(24, 24) }
            Image { source: "image://spark-icons/tablet-dark/no-such-icon"; sourceSize: Qt.size(24, 24) }
        })",
                      QUrl());
    const std::unique_ptr<QObject> row(component.create());
    ASSERT_NE(row, nullptr) << component.errorString().toStdString();
    const auto images = qobject_cast<QQuickItem*>(row.get())->childItems();
    ASSERT_EQ(images.size(), 2);
    for (const auto* image : images) {
        constexpr int kReady = 1; // Image.Ready
        EXPECT_EQ(image->property("status").toInt(), kReady);
        EXPECT_EQ(image->implicitWidth(), 24.0);
    }
}

} // namespace
