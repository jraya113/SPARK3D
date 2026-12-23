#pragma once

#include <QObject>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

#include <pthread.h>
#include <time.h>

namespace spark3d::ui::shell {

/// Keeps the app from waiting for ever for a drawing surface that Android has already made.
///
/// Before Qt 6.12 draws a window for the first time, and again after the app comes back from the
/// background, it asks Android for a surface and then makes its main thread wait for it. Android
/// makes the surface on its own thread. When that thread is quicker than Qt's, which happens on a
/// busy device, Qt isn't listening yet when the surface is announced and drops the news
/// (QAndroidPlatformWindow::setSurface looks at a flag that createSurface sets only after it has
/// asked). Qt's main thread then waits for ever and the window stays empty.
///
/// While a window may be waiting, this object looks at Qt's main thread twice a second. When that
/// thread has neither run its event loop nor used the processor for a second, and Android has a
/// surface, it makes Android take the surface away and give it again. Qt listens by then.
///
/// Make it on Qt's main thread once the application object exists, and keep it while the app runs.
class AndroidSurfaceGuard : public QObject {
public:
    explicit AndroidSurfaceGuard(QObject* application);
    ~AndroidSurfaceGuard() override;

    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    /// A window may ask for a surface soon.
    void Arm();
    void Watch();

    using Clock = std::chrono::steady_clock;

    clockid_t mainThreadTime_{};
    bool hasMainThreadTime_ = false;
    std::atomic<long> answered_{0};
    std::mutex mutex_;
    std::condition_variable wake_;
    Clock::time_point until_{}; // Guarded by mutex_
    bool stop_ = false;         // Guarded by mutex_
    std::thread watcher_;
};

} // namespace spark3d::ui::shell
