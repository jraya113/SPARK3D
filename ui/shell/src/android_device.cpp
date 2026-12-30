#include "android_device.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJniObject>
#include <QStandardPaths>
#include <QString>

namespace spark3d::ui::shell {

bool IsPhone() {
    const auto resources = QJniObject::callStaticObjectMethod(
        "android/content/res/Resources", "getSystem", "()Landroid/content/res/Resources;");
    const auto screen = resources.callObjectMethod("getConfiguration", "()Landroid/content/res/Configuration;");
    constexpr int kSmallestTabletDp = 600; // Where Android itself draws the line
    if (screen.isValid() && screen.getField<jint>("smallestScreenWidthDp") < kSmallestTabletDp) {
        return true;
    }
    const QJniObject context = QNativeInterface::QAndroidApplication::context();
    const auto packages = context.callObjectMethod("getPackageManager", "()Landroid/content/pm/PackageManager;");
    const auto hinge = QJniObject::fromString(QStringLiteral("android.hardware.sensor.hinge_angle"));
    return packages.isValid() && packages.callMethod<jboolean>("hasSystemFeature", "(Ljava/lang/String;)Z", hinge.object<jstring>());
}

void KeepWide() {
    constexpr jint kSensorLandscape = 6; // ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE
    QJniObject activity = QNativeInterface::QAndroidApplication::context();
    if (activity.isValid() && QNativeInterface::QAndroidApplication::isActivityContext()) {
        activity.callMethod<void>("setRequestedOrientation", "(I)V", kSensorLandscape);
    }
}

void PrepareSurroundings() {
    // Android has no /tmp, and a picked file is opened and saved through a temporary copy. Qt's start in
    // Java already names this folder, but the program must not depend on that arriving here.
    if (const QString cache = QStandardPaths::writableLocation(QStandardPaths::CacheLocation); !cache.isEmpty() && QDir().mkpath(cache)) {
        qputenv("TMPDIR", QFile::encodeName(cache));
    }
    // Keyboards such as Gboard hold a word back until it is finished, even where a field asks for each letter at once
    // with ImhNoPredictiveText. Lists that search while someone types would then lag behind. Qt has this way around it.
    qputenv("QT_ANDROID_ENABLE_WORKAROUND_TO_DISABLE_PREDICTIVE_TEXT", "1");
}

} // namespace spark3d::ui::shell
