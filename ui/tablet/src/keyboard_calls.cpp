#include "keyboard_calls.hpp"

#include <QtGlobal>

#ifdef Q_OS_ANDROID
#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QEvent>
#include <QThread>

#include <private/qguiapplication_p.h>
#include <private/qjnihelpers_p.h>
#include <qpa/qplatforminputcontext.h>
#include <qpa/qplatformintegration.h>

#include <chrono>
#endif

namespace spark3d::ui::tablet {

void AnswerKeyboard() {
#ifdef Q_OS_ANDROID
    using namespace std::chrono_literals;
    auto* integration = QGuiApplicationPrivate::platformIntegration();
    QObject* keyboard = integration ? integration->inputContext() : nullptr;
    static bool isAnswering = false; // An answer can open a window, and the lock stays taken until it ends.
    if (!keyboard || isAnswering) {
        return;
    }
    isAnswering = true;
    // A question arrives at once. The limit is for a lock that something else holds.
    const QDeadlineTimer limit(300ms);
    bool isFree = QtAndroidPrivate::acquireAndroidDeadlockProtector();
    while (!isFree && !limit.hasExpired()) {
        QCoreApplication::sendPostedEvents(keyboard, QEvent::MetaCall);
        QThread::sleep(1ms);
        isFree = QtAndroidPrivate::acquireAndroidDeadlockProtector();
    }
    if (isFree) {
        QtAndroidPrivate::releaseAndroidDeadlockProtector();
    }
    isAnswering = false;
#endif
}

} // namespace spark3d::ui::tablet
