#include "spark3d/ui/shell/spark_shell_window.hpp"

#include <QApplication>
#include <QSurfaceFormat>
#include <QTimer>
#if defined(__ANDROID__)
#include <QQuickWindow>
#include <QSGRendererInterface>
#else
#include <QVTKOpenGLNativeWidget.h>
#endif

#include <cmath>
#include <iostream>

int main(int argc, char* argv[]) {
#if defined(__ANDROID__)
    // Android GLES 3.0 + Qt Quick OpenGL scene graph for QQuickVTKItem.
    QQuickWindow::setGraphicsApi(QSGRendererInterface::OpenGL);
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
    app.setApplicationVersion(QStringLiteral("0.1.0"));

    bool selfTest = false;
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--self-test") {
            selfTest = true;
        }
    }

    spark3d::ui::shell::SparkShellWindow window;
    window.show();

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
