#include "spark3d/ui/shell/running_window.hpp"

#include "spark3d/ui/desktop/app_image.hpp"
#include "spark3d/ui/desktop/open_handover.hpp"
#include "spark3d/ui/shell/spark_shell_window.hpp"

#include <QApplication>
#include <QTimer>
#include <QUrl>

namespace spark3d::ui::shell {

void TakeFilesFromVault(SparkShellWindow& window) {
    const auto take = [&window](const QString& file) {
        if (QApplication::activeModalWidget() || QApplication::activePopupWidget()) {
            return false; // A question is open. Another window does not disturb it.
        }
        QTimer::singleShot(0, &window, [&window, file]() {
            window.setWindowState(window.windowState() & ~Qt::WindowMinimized);
            window.raise();
            window.activateWindow();
            window.OpenUrl(QUrl::fromLocalFile(file));
        });
        return true;
    };
    auto* listener = new desktop::OpenListener(desktop::ProgramFile(), take, &window);
    listener->Listen();
    // When the window that listened is closed, the next one that the user turns to takes over.
    QObject::connect(qApp, &QGuiApplication::applicationStateChanged, listener, [listener](Qt::ApplicationState state) {
        if (state == Qt::ApplicationActive) {
            listener->Listen();
        }
    });
}

} // namespace spark3d::ui::shell
