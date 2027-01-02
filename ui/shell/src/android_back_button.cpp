#include "android_back_button.hpp"

#include "spark3d/ui/desktop/touch_dialogs.hpp"

#include <QCoreApplication>
#include <QFuture>
#include <QJniEnvironment>
#include <QJniObject>
#include <QVariant>
#include <QtLogging>

#include <atomic>

namespace spark3d::ui::shell {

namespace {

/// Qt has not come to the last press yet. More of them, made while a window opens slowly, would close too much.
std::atomic<bool> isWaiting{false};

/// On Android's own thread, which must not wait for Qt here.
void GoBack(JNIEnv* /*env*/, jclass /*activity*/) {
    auto* app = QCoreApplication::instance();
    if (!app || isWaiting.exchange(true)) {
        return;
    }
    QMetaObject::invokeMethod(app, []() {
        isWaiting = false;
        if (!desktop::PressBack()) {
            PutIntoBackground();
        }
    }, Qt::QueuedConnection);
}

} // namespace

void PutIntoBackground() {
    const auto pending = QNativeInterface::QAndroidApplication::runOnAndroidMainThread([]() {
        const QJniObject activity = QNativeInterface::QAndroidApplication::context();
        if (activity.isValid() && QNativeInterface::QAndroidApplication::isActivityContext()) {
            activity.callMethod<jboolean>("moveTaskToBack", "(Z)Z", static_cast<jboolean>(true));
        }
        return QVariant();
    });
    static_cast<void>(pending);
}

void ListenToBackButton() {
    QJniEnvironment env;
    // JNI takes the address of a function in this form only.
    if (!env.registerNativeMethods("org/spark3d/app/SparkActivity", {{"goBack", "()V", reinterpret_cast<void*>(GoBack)}})) {
        qWarning("Spark Designer does not get the back button of Android");
    }
}

} // namespace spark3d::ui::shell
