#include "android_screen_size.hpp"

#include <QCoreApplication>
#include <QFuture>
#include <QJniObject>
#include <QTimer>
#include <QVariant>
#include <QtLogging>

namespace spark3d::ui::shell {

namespace {

/// Repeats the report of Qt's QtRootLayout.java. Runs on Android's own thread, as the report itself does.
void ReportSize() {
    constexpr jint kContent = 0x01020002; // android.R.id.content, which holds Qt's view
    const QJniObject activity = QNativeInterface::QAndroidApplication::context();
    if (!activity.isValid() || !QNativeInterface::QAndroidApplication::isActivityContext()) {
        return;
    }
    const QJniObject content = activity.callObjectMethod("findViewById", "(I)Landroid/view/View;", kContent);
    if (!content.isValid() || content.callMethod<jint>("getChildCount") == 0) {
        return;
    }
    const QJniObject place = content.callObjectMethod("getChildAt", "(I)Landroid/view/View;", jint{0});
    const auto width = place.callMethod<jint>("getWidth");
    const auto height = place.callMethod<jint>("getHeight");
    if (width <= 0 || height <= 0) {
        return; // Not laid out yet. Android will report it.
    }
    qInfo("Spark Designer has a place of %d x %d pixels", width, height);
    QJniObject::callStaticMethod<void>("org/qtproject/qt/android/QtDisplayManager", "handleLayoutSizeChanged", "(II)V", width,
                                       height);
}

} // namespace

void TellSizeAfterStart(QObject* application) {
    // Qt takes reports from its first event on, which was posted before this one.
    QTimer::singleShot(0, application, []() {
        static_cast<void>(QNativeInterface::QAndroidApplication::runOnAndroidMainThread([]() {
            ReportSize();
            return QVariant();
        }));
    });
}

} // namespace spark3d::ui::shell
