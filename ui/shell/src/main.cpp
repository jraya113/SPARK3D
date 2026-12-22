#include "spark3d/ui/shell/spark_shell_window.hpp"

#include <QApplication>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QStyleFactory>
#include <QSurfaceFormat>
#include <QTimer>
#include <QtGlobal>
#if !defined(Q_OS_ANDROID) && !defined(Q_OS_IOS)
#include <QVTKOpenGLNativeWidget.h>
#endif

#include <cmath>
#include <iostream>

int main(int argc, char* argv[]) {
    // CRITICAL on Windows: QQuickWidget defaults to D3D11, which is incompatible with
    // QOpenGLWidget / QVTKOpenGLNativeWidget and causes a SOLID BLACK 3D viewport!
    // Force Qt Quick's RHI scene graph onto OpenGL on ALL platforms.
    QQuickWindow::setGraphicsApi(QSGRendererInterface::OpenGL);

#if defined(Q_OS_ANDROID) || defined(Q_OS_IOS)
    // GLES 3.0 + Qt Quick OpenGL scene graph for QQuickVTKItem.
    QSurfaceFormat fmt;
    fmt.setRenderableType(QSurfaceFormat::OpenGLES);
    fmt.setMajorVersion(3);
    fmt.setMinorVersion(0);
    fmt.setDepthBufferSize(24);
    fmt.setStencilBufferSize(8);
    QSurfaceFormat::setDefaultFormat(fmt);
#else
    // Required by VTK's QVTKOpenGLNativeWidget on desktop OpenGL.
    // Disable MSAA samples on the default Qt FBO to avoid black frames on Windows 11 GPUs/RDP.
    QSurfaceFormat fmt = QVTKOpenGLNativeWidget::defaultFormat();
    fmt.setSamples(0);
    QSurfaceFormat::setDefaultFormat(fmt);
#endif

    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("SPARK3D"));
    app.setApplicationVersion(QStringLiteral(SPARK3D_VERSION));

    // Fusion looks the same everywhere and follows the palette that the desktop workspace sets, so
    // Windows 11 Dark Mode never renders unreadable text inside docks, trees, or dialogs.
    app.setStyle(QStyleFactory::create(QStringLiteral("Fusion")));

    bool selfTest = false;
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--self-test") {
            selfTest = true;
        }
    }

    spark3d::ui::shell::SparkShellWindow window;
#ifdef Q_OS_IOS
    // iPadOS starts the app in the background, where drawing is not allowed. A window shown that
    // early never gets a working graphics context and stays black, so wait for the foreground.
    if (QGuiApplication::applicationState() == Qt::ApplicationSuspended) {
        QObject::connect(&app, &QGuiApplication::applicationStateChanged, &window,
                         [&window](Qt::ApplicationState state) {
                             if (state != Qt::ApplicationSuspended && !window.isVisible()) {
                                 window.show();
                             }
                         });
    } else {
        window.show();
    }
#else
    window.show();
#endif

    if (selfTest) {
        QTimer::singleShot(300, &app, [&]() {
            const auto camBefore = window.Viewport()->CaptureCameraState();
            const auto bodiesBefore = window.Session().ListBodies().size();

            // Verify live Desktop -> Tablet -> Desktop switch preserves camera & document.
            window.ToggleMode();
            const auto camTablet = window.Viewport()->CaptureCameraState();
            window.ToggleMode();
            const auto camAfter = window.Viewport()->CaptureCameraState();

            const bool camPreserved =
                std::abs(camBefore.position[0] - camTablet.position[0]) < 1.0e-3 &&
                std::abs(camBefore.position[0] - camAfter.position[0]) < 1.0e-3 &&
                std::abs(camBefore.focalPoint[2] - camAfter.focalPoint[2]) < 1.0e-3;
            const bool docPreserved = window.Session().ListBodies().size() == bodiesBefore;

            // Verify picking center pixel hits the seeded test solid.
            const int cx = window.Viewport()->width() / 2;
            const int cy = window.Viewport()->height() / 2;
            const auto sel = window.Viewport()->PickAtPixel(cx, cy);

            std::cout << "SELF_TEST size=" << window.Viewport()->width() << "x"
                      << window.Viewport()->height() << " dpr=" << window.Viewport()->devicePixelRatioF()
                      << " camPos=(" << camAfter.position[0] << "," << camAfter.position[1] << "," << camAfter.position[2] << ")"
                      << " camFp=(" << camAfter.focalPoint[0] << "," << camAfter.focalPoint[1] << "," << camAfter.focalPoint[2] << ")"
                      << " camPreserved=" << camPreserved
                      << " docPreserved=" << docPreserved
                      << " pickedKind=" << static_cast<int>(sel.kind)
                      << " pickedLabel=" << sel.label << std::endl;

            const bool ok = camPreserved && docPreserved &&
                            sel.kind != spark3d::viewport::SelectionKind::None;
            app.exit(ok ? 0 : 1);
        });
    }

    return app.exec();
}
