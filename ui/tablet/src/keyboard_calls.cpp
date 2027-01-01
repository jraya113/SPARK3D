#include "keyboard_calls.hpp"

#include <QtGlobal>

#ifdef Q_OS_ANDROID
#include "surface_turn.hpp"

#include <QAccessible>
#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QEvent>
#include <QFuture>
#include <QPointer>
#include <QThread>
#include <QVariant>

#include <private/qguiapplication_p.h>
#include <private/qjnihelpers_p.h>
#include <qpa/qplatforminputcontext.h>
#include <qpa/qplatformintegration.h>

#include <chrono>
#include <memory>
#include <vector>
#endif

namespace spark3d::ui::tablet {

#ifdef Q_OS_ANDROID
namespace {

/// Answers what a screen reader has asked. Qt sends its questions to a plain object that belongs to the application.
void AnswerReader() {
    std::vector<QPointer<QObject>> plain; // An answer can change the list of children.
    for (QObject* child : QCoreApplication::instance()->children()) {
        if (child->metaObject() == &QObject::staticMetaObject) {
            plain.emplace_back(child);
        }
    }
    for (const auto& child : plain) {
        if (child) {
            QCoreApplication::sendPostedEvents(child, QEvent::MetaCall);
        }
    }
}

bool IsLockTaken() {
    if (!QtAndroidPrivate::acquireAndroidDeadlockProtector()) {
        return true;
    }
    QtAndroidPrivate::releaseAndroidDeadlockProtector();
    return false;
}

} // namespace
#endif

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
        AnswerReader();
        QThread::sleep(1ms);
        isFree = QtAndroidPrivate::acquireAndroidDeadlockProtector();
    }
    if (isFree) {
        QtAndroidPrivate::releaseAndroidDeadlockProtector();
    }
    isAnswering = false;
#endif
}

void KeepReaderAway() {
#ifdef Q_OS_ANDROID
    using namespace std::chrono_literals;
    static bool isWaiting = false; // An answer can show another window.
    if (!QAccessible::isActive() || isWaiting) {
        return;
    }
    isWaiting = true;
    const auto turn = std::make_shared<SurfaceTurn>();
    static_cast<void>(QNativeInterface::QAndroidApplication::runOnAndroidMainThread([turn]() {
        turn->Hold(IsLockTaken, 2000ms); // Android complains about an app whose thread is still for 5 s.
        return QVariant();
    }));
    if (turn->WaitUntilHeld(AnswerReader, 500ms)) {
        // The window is drawn by then, whether it needed a surface or not.
        QMetaObject::invokeMethod(QCoreApplication::instance(), [turn]() { turn->End(); }, Qt::QueuedConnection);
    }
    isWaiting = false;
#endif
}

} // namespace spark3d::ui::tablet
