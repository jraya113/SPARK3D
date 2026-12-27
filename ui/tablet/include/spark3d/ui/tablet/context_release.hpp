#pragma once

#include <QGuiApplication>
#include <QObject>

namespace spark3d::ui::tablet {

/// Keeps Qt's idea of the current OpenGL context true on Android, for as long as this object exists.
///
/// When the app goes into the background or a window goes away, Qt 6.12 destroys the surface of the window
/// and takes the context from the thread with EGL directly. QOpenGLContext still calls it current, so a
/// picture inside a window that is drawn before the window itself gets no context, and the driver crashes.
/// Here the context is given back through Qt first. The next picture then makes it current again.
class ContextRelease : public QObject {
public:
    explicit ContextRelease(QGuiApplication& app);

    bool eventFilter(QObject* watched, QEvent* event) override;
};

} // namespace spark3d::ui::tablet
