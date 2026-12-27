#include "spark3d/ui/tablet/context_release.hpp"

#include <QEvent>
#include <QOpenGLContext>
#include <QPlatformSurfaceEvent>

namespace spark3d::ui::tablet {

namespace {

void Release() {
    if (auto* context = QOpenGLContext::currentContext()) {
        context->doneCurrent();
    }
}

} // namespace

ContextRelease::ContextRelease(QGuiApplication& app)
    : QObject(&app) {
    app.installEventFilter(this);
    connect(&app, &QGuiApplication::applicationStateChanged, this, [](Qt::ApplicationState state) {
        if (state <= Qt::ApplicationHidden) { // Qt destroys the surfaces in these states.
            Release();
        }
    });
}

bool ContextRelease::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::PlatformSurface && watched->isWindowType() &&
        static_cast<QPlatformSurfaceEvent*>(event)->surfaceEventType() == QPlatformSurfaceEvent::SurfaceAboutToBeDestroyed) {
        Release();
    }
    return QObject::eventFilter(watched, event);
}

} // namespace spark3d::ui::tablet
