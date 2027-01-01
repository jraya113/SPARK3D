#include "android_surface_guard.hpp"

#include "spark3d/ui/shell/stalled_thread.hpp"

#include <QCoreApplication>
#include <QEvent>
#include <QFuture>
#include <QGuiApplication>
#include <QJniEnvironment>
#include <QJniObject>
#include <QVariant>
#include <QtLogging>

namespace spark3d::ui::shell {

namespace {

constexpr auto kLook = std::chrono::milliseconds(500);
/// How long after a window appeared or the app came back the main thread is watched. It is watched
/// for longer while it doesn't answer.
constexpr auto kWatched = std::chrono::seconds(10);

/// Makes Android announce the surface of every view that has one once more. Runs on Android's own
/// thread. Returns how many surfaces there were.
int AnnounceSurfacesAgain(const QJniObject& view, QJniEnvironment& env, jclass groupClass, jclass textureClass,
                          jclass surfaceClass) {
    constexpr jint kVisible = 0;   // View.VISIBLE
    constexpr jint kInvisible = 4; // View.INVISIBLE
    if (!view.isValid()) {
        return 0;
    }
    // Qt draws a window into a TextureView, or into a SurfaceView when it is the only window.
    if (env->IsInstanceOf(view.object(), textureClass)) {
        const QJniObject listener = view.callObjectMethod("getSurfaceTextureListener",
                                                          "()Landroid/view/TextureView$SurfaceTextureListener;");
        const QJniObject texture = view.callObjectMethod("getSurfaceTexture", "()Landroid/graphics/SurfaceTexture;");
        if (!view.callMethod<jboolean>("isAvailable") || !listener.isValid() || !texture.isValid()) {
            return 0;
        }
        // The same call that Android made when the surface was new.
        listener.callMethod<void>("onSurfaceTextureAvailable", "(Landroid/graphics/SurfaceTexture;II)V", texture.object(),
                                  view.callMethod<jint>("getWidth"), view.callMethod<jint>("getHeight"));
        return 1;
    }
    if (env->IsInstanceOf(view.object(), surfaceClass)) {
        const QJniObject holder = view.callObjectMethod("getHolder", "()Landroid/view/SurfaceHolder;");
        const QJniObject surface = holder.callObjectMethod("getSurface", "()Landroid/view/Surface;");
        if (view.callMethod<jint>("getVisibility") != kVisible || !surface.isValid() ||
            !surface.callMethod<jboolean>("isValid")) {
            return 0;
        }
        // Android takes the surface of a hidden view away and makes a new one when it shows again.
        view.callMethod<void>("setVisibility", "(I)V", kInvisible);
        view.callMethod<void>("setVisibility", "(I)V", kVisible);
        return 1;
    }
    int count = 0;
    if (env->IsInstanceOf(view.object(), groupClass)) {
        const jint children = view.callMethod<jint>("getChildCount");
        for (jint i = 0; i < children; ++i) {
            count += AnnounceSurfacesAgain(view.callObjectMethod("getChildAt", "(I)Landroid/view/View;", i), env,
                                           groupClass, textureClass, surfaceClass);
        }
    }
    return count;
}

void AnnounceSurfacesAgain() {
    const auto pending = QNativeInterface::QAndroidApplication::runOnAndroidMainThread([]() {
        QJniEnvironment env;
        const QJniObject activity = QNativeInterface::QAndroidApplication::context();
        if (!activity.isValid() || !QNativeInterface::QAndroidApplication::isActivityContext()) {
            return QVariant();
        }
        const QJniObject window = activity.callObjectMethod("getWindow", "()Landroid/view/Window;");
        const QJniObject top = window.callObjectMethod("getDecorView", "()Landroid/view/View;");
        const int count = AnnounceSurfacesAgain(top, env, env.findClass("android/view/ViewGroup"),
                                                env.findClass("android/view/TextureView"),
                                                env.findClass("android/view/SurfaceView"));
        if (count > 0) {
            qWarning("Spark Designer waited for a drawing surface that Android had made already, and asked for it again (%d)",
                     count);
        }
        return QVariant();
    });
    static_cast<void>(pending);
}

} // namespace

AndroidSurfaceGuard::AndroidSurfaceGuard(QObject* application)
    : QObject(application) {
    hasMainThreadTime_ = pthread_getcpuclockid(pthread_self(), &mainThreadTime_) == 0;
    application->installEventFilter(this);
    if (const auto* gui = qobject_cast<QGuiApplication*>(application)) {
        connect(gui, &QGuiApplication::applicationStateChanged, this, [this]() { Arm(); });
    }
    Arm();
    watcher_ = std::thread([this]() { Watch(); });
}

AndroidSurfaceGuard::~AndroidSurfaceGuard() {
    {
        const std::lock_guard lock(mutex_);
        stop_ = true;
    }
    wake_.notify_all();
    watcher_.join();
}

bool AndroidSurfaceGuard::eventFilter(QObject* /*watched*/, QEvent* event) {
    if (event->type() == QEvent::PlatformSurface || event->type() == QEvent::Expose) {
        Arm();
    }
    return false;
}

void AndroidSurfaceGuard::Arm() {
    {
        const std::lock_guard lock(mutex_);
        until_ = Clock::now() + kWatched;
    }
    wake_.notify_all();
}

void AndroidSurfaceGuard::Watch() {
    StalledThread mainThread;
    long asked = 0;
    std::unique_lock lock(mutex_);
    while (!stop_) {
        // An unanswered request keeps the watch going: the main thread may be waiting.
        if (answered_.load() >= asked && Clock::now() >= until_) {
            mainThread.Reset();
            wake_.wait(lock, [this]() { return stop_ || Clock::now() < until_; });
            continue;
        }
        if (answered_.load() >= asked) {
            ++asked;
            QMetaObject::invokeMethod(this, [this, asked]() { answered_.store(asked); }, Qt::QueuedConnection);
        }
        if (wake_.wait_for(lock, kLook, [this]() { return stop_; })) {
            break;
        }
        timespec used{};
        if (!hasMainThreadTime_ || clock_gettime(mainThreadTime_, &used) != 0) {
            continue;
        }
        const auto time = std::chrono::seconds(used.tv_sec) + std::chrono::nanoseconds(used.tv_nsec);
        if (mainThread.Look(answered_.load() >= asked, time)) {
            AnnounceSurfacesAgain();
        }
    }
}

} // namespace spark3d::ui::shell
