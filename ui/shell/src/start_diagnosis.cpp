// TEMPORARY, for the branch claude/android-start-diagnosis only.
#include "start_diagnosis.hpp"

#include <QCoreApplication>
#include <QFuture>
#include <QGuiApplication>
#include <QJniEnvironment>
#include <QJniObject>
#include <QLoggingCategory>
#include <QString>
#include <QTimer>
#include <QVariant>
#include <QtLogging>
#include <QWindow>

#include <android/log.h>
#include <dirent.h>
#include <dlfcn.h>
#include <time.h>
#include <pthread.h>
#include <signal.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <sys/system_properties.h>
#include <sys/uio.h>
#include <ucontext.h>
#include <unistd.h>

#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

namespace spark3d::ui::shell::diagnosis {

namespace {

constexpr const char* kTag = "SPARK3D-DIAG";
constexpr int kMaxFrames = 48;

std::atomic<int> guiTid{0};
std::atomic<long> heartbeats{0};
std::atomic<bool> starving{false};
std::chrono::steady_clock::time_point began;

// Filled by the signal handler of the thread that is asked for its stack.
std::array<std::uintptr_t, kMaxFrames> frames{};
std::atomic<int> frameCount{-1};

long long SinceStartMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - began).count();
}

#define Log(...) __android_log_print(ANDROID_LOG_INFO, kTag, __VA_ARGS__)

/// Reads memory that may not exist, without a crash.
bool SafeRead(std::uintptr_t address, void* into, std::size_t size) {
    iovec local{into, size};
    iovec remote{reinterpret_cast<void*>(address), size};
    return process_vm_readv(getpid(), &local, 1, &remote, 1, 0) == static_cast<ssize_t>(size);
}

std::atomic<bool> freezing{false};
std::atomic<bool> frozen{false};
std::atomic<bool> waitSeen{false};
std::atomic<long> freezes{0};

void OnSignal(int /*signal*/, siginfo_t* /*info*/, void* context) {
    if (freezing.load(std::memory_order_acquire)) {
        // Holds the thread still for as long as the other thread says.
        freezes.fetch_add(1, std::memory_order_relaxed);
        while (frozen.load(std::memory_order_acquire)) {
            timespec nap{0, 100000};
            nanosleep(&nap, nullptr);
        }
        return;
    }
    const auto* user = static_cast<const ucontext_t*>(context);
    int count = 0;
#if defined(__aarch64__)
    frames[static_cast<std::size_t>(count++)] = static_cast<std::uintptr_t>(user->uc_mcontext.pc);
    frames[static_cast<std::size_t>(count++)] = static_cast<std::uintptr_t>(user->uc_mcontext.regs[30]);
    auto frame = static_cast<std::uintptr_t>(user->uc_mcontext.regs[29]);
    while (count < kMaxFrames && frame != 0 && (frame & 7U) == 0) {
        std::uintptr_t record[2] = {0, 0};
        if (!SafeRead(frame, record, sizeof(record))) {
            break;
        }
        frames[static_cast<std::size_t>(count++)] = record[1];
        if (record[0] <= frame) {
            break;
        }
        frame = record[0];
    }
#else
    static_cast<void>(user);
#endif
    frameCount.store(count, std::memory_order_release);
}

/// The state letter of a thread (R runs, S sleeps) and the processor time it has used, in ms.
bool ThreadState(int tid, char& state, long long& cpuMs, std::string& name) {
    char path[64];
    std::snprintf(path, sizeof(path), "/proc/self/task/%d/stat", tid);
    std::FILE* file = std::fopen(path, "r");
    if (!file) {
        return false;
    }
    char text[1024] = {0};
    const std::size_t got = std::fread(text, 1, sizeof(text) - 1, file);
    std::fclose(file);
    text[got] = 0;
    const char* open = std::strchr(text, '(');
    const char* close = std::strrchr(text, ')');
    if (!open || !close || close[1] == 0) {
        return false;
    }
    name.assign(open + 1, close);
    state = close[2];
    unsigned long long utime = 0;
    unsigned long long stime = 0;
    // After the state: ppid pgrp session tty tpgid flags minflt cminflt majflt cmajflt utime stime
    if (std::sscanf(close + 4, "%*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %llu %llu", &utime, &stime) != 2) {
        return false;
    }
    cpuMs = static_cast<long long>((utime + stime) * 1000ULL / static_cast<unsigned long long>(sysconf(_SC_CLK_TCK)));
    return true;
}

std::vector<int> Threads() {
    std::vector<int> tids;
    if (DIR* folder = opendir("/proc/self/task")) {
        while (const dirent* entry = readdir(folder)) {
            const int tid = std::atoi(entry->d_name);
            if (tid > 0) {
                tids.push_back(tid);
            }
        }
        closedir(folder);
    }
    return tids;
}

void DumpStack(int tid, const std::string& name) {
    frameCount.store(-1, std::memory_order_release);
    if (syscall(SYS_tgkill, getpid(), tid, SIGUSR2) != 0) {
        Log("stack of %d %s: no signal, errno %d", tid, name.c_str(), errno);
        return;
    }
    for (int i = 0; i < 300 && frameCount.load(std::memory_order_acquire) < 0; ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    const int count = frameCount.load(std::memory_order_acquire);
    if (count < 0) {
        Log("stack of %d %s: the thread did not answer the signal", tid, name.c_str());
        return;
    }
    for (int i = 0; i < count; ++i) {
        const std::uintptr_t address = frames[static_cast<std::size_t>(i)];
        Dl_info info{};
        if (dladdr(reinterpret_cast<void*>(address), &info) != 0 && info.dli_fname) {
            const char* file = std::strrchr(info.dli_fname, '/');
            const auto inFile = address - reinterpret_cast<std::uintptr_t>(info.dli_fbase);
            const auto inSymbol = info.dli_saddr ? address - reinterpret_cast<std::uintptr_t>(info.dli_saddr) : 0;
            Log("stack %d %s #%02d %s +0x%zx %s +0x%zx", tid, name.c_str(), i, file ? file + 1 : info.dli_fname,
                static_cast<std::size_t>(inFile), info.dli_sname ? info.dli_sname : "?", static_cast<std::size_t>(inSymbol));
        } else {
            Log("stack %d %s #%02d 0x%zx", tid, name.c_str(), i, static_cast<std::size_t>(address));
        }
    }
}

void DumpView(const QJniObject& view, int depth, QJniEnvironment& env, jclass groupClass, jclass surfaceClass) {
    if (!view.isValid() || depth > 12) {
        return;
    }
    const QString name = view.callObjectMethod("getClass", "()Ljava/lang/Class;")
                             .callObjectMethod("getName", "()Ljava/lang/String;")
                             .toString();
    const int visibility = view.callMethod<jint>("getVisibility");
    const int width = view.callMethod<jint>("getWidth");
    const int height = view.callMethod<jint>("getHeight");
    const bool attached = view.callMethod<jboolean>("isAttachedToWindow");
    int surface = -1;
    if (env->IsInstanceOf(view.object(), surfaceClass)) {
        const QJniObject holder = view.callObjectMethod("getHolder", "()Landroid/view/SurfaceHolder;");
        const QJniObject made = holder.callObjectMethod("getSurface", "()Landroid/view/Surface;");
        surface = made.isValid() && made.callMethod<jboolean>("isValid") ? 1 : 0;
    }
    if (name.endsWith(QLatin1String("TextureView"))) {
        surface = view.callMethod<jboolean>("isAvailable") ? 1 : 0;
    }
    Log("view %*s%s visibility=%d size=%dx%d attached=%d surfaceValid=%d", depth * 2, "", name.toUtf8().constData(),
        visibility, width, height, attached ? 1 : 0, surface);
    if (env->IsInstanceOf(view.object(), groupClass)) {
        const int children = view.callMethod<jint>("getChildCount");
        for (int i = 0; i < children; ++i) {
            DumpView(view.callObjectMethod("getChildAt", "(I)Landroid/view/View;", static_cast<jint>(i)), depth + 1, env,
                     groupClass, surfaceClass);
        }
    }
}

/// What Android's own thread knows: the state that Qt's Java part keeps, and the views.
void DumpJavaSide() {
    std::atomic<bool> ran{false};
    const auto pending = QNativeInterface::QAndroidApplication::runOnAndroidMainThread([&ran]() {
        QJniEnvironment env;
        const QJniObject details = QJniObject::getStaticObjectField(
            "org/qtproject/qt/android/QtNative", "m_stateDetails",
            "Lorg/qtproject/qt/android/QtNative$ApplicationStateDetails;");
        const QJniObject tracker = QJniObject::getStaticObjectField(
            "org/qtproject/qt/android/QtNative", "m_backgroundActionsTracker",
            "Lorg/qtproject/qt/android/BackgroundActionsTracker;");
        Log("java: Qt state=%d waiting actions=%d", details.isValid() ? static_cast<int>(details.getField<jint>("state")) : -1,
            tracker.isValid() ? static_cast<int>(tracker.callMethod<jint>("getActionsCount")) : -1);
        const QJniObject activity = QNativeInterface::QAndroidApplication::context();
        const QJniObject window = activity.callObjectMethod("getWindow", "()Landroid/view/Window;");
        const QJniObject decor = window.callObjectMethod("getDecorView", "()Landroid/view/View;");
        DumpView(decor, 0, env, env.findClass("android/view/ViewGroup"), env.findClass("android/view/SurfaceView"));
        ran.store(true);
        return QVariant();
    });
    static_cast<void>(pending);
    for (int i = 0; i < 500 && !ran.load(); ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    if (!ran.load()) {
        Log("java: Android's own thread did not run the request within 5 s");
        std::this_thread::sleep_for(std::chrono::seconds(20)); // The request refers to this function's variables.
    }
}

void DumpEverything(const char* why) {
    Log("DUMP BEGIN (%s) at %lld ms, heartbeats %ld", why, SinceStartMs(), heartbeats.load());
    if (qGuiApp) {
        // Read from another thread: good enough to look at, not to rely on.
        Log("qt: application state %d", static_cast<int>(QGuiApplication::applicationState()));
        const auto windows = QGuiApplication::allWindows();
        for (const QWindow* window : windows) {
            Log("qt: window %s visible=%d exposed=%d handle=%d size=%dx%d", window->metaObject()->className(),
                window->isVisible() ? 1 : 0, window->isExposed() ? 1 : 0, window->handle() ? 1 : 0, window->width(),
                window->height());
        }
    }
    for (const int tid : Threads()) {
        char state = '?';
        long long cpuMs = 0;
        std::string name;
        if (!ThreadState(tid, state, cpuMs, name)) {
            continue;
        }
        Log("thread %d %s state=%c cpu=%lld ms", tid, name.c_str(), state, cpuMs);
    }
    for (const int tid : Threads()) {
        char state = '?';
        long long cpuMs = 0;
        std::string name;
        if (!ThreadState(tid, state, cpuMs, name) || tid == gettid()) {
            continue;
        }
        if (tid == guiTid.load() || name.rfind("QQml", 0) == 0 || name.rfind("QSG", 0) == 0 ||
            name.rfind("Thread (", 0) == 0 || name.rfind("QThread", 0) == 0) {
            DumpStack(tid, name);
        }
    }
    DumpJavaSide();
    Log("DUMP END (%s)", why);
}

void Watch() {
    pthread_setname_np(pthread_self(), "spark3d-diag");
    long last = -1;
    int still = 0;
    int dumps = 0;
    for (;;) {
        std::this_thread::sleep_for(std::chrono::seconds(1));
        const long now = heartbeats.load();
        still = now == last ? still + 1 : 0;
        last = now;
        // The first turn of the event loop comes after the window has shown its first picture.
        if (still >= 30 && dumps < 4) {
            ++dumps;
            DumpEverything(now == 0 ? "no turn of the event loop yet" : "the event loop stopped turning");
            still = 0;
        }
    }
}

QtMessageHandler earlier = nullptr;

/// Sees when Qt's main thread begins to wait for the surface of a window.
void OnMessage(QtMsgType type, const QMessageLogContext& context, const QString& text) {
    if (text.contains(QLatin1String("waiting for Surface"))) {
        waitSeen.store(true);
    }
    if (earlier) {
        earlier(type, context, text);
    } else {
        __android_log_print(ANDROID_LOG_INFO, "Qt", "%s", text.toUtf8().constData());
    }
}

/// Stops the main thread for 25 ms again and again, with half a millisecond of work in between,
/// until it begins to wait for the surface. Android's own thread goes on meanwhile.
void Freeze() {
    pthread_setname_np(pthread_self(), "spark3d-freeze");
    const auto start = std::chrono::steady_clock::now();
    freezing.store(true);
    while (!waitSeen.load() && std::chrono::steady_clock::now() - start < std::chrono::seconds(70)) {
        frozen.store(true);
        syscall(SYS_tgkill, getpid(), guiTid.load(), SIGUSR2);
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
        frozen.store(false);
        std::this_thread::sleep_for(std::chrono::microseconds(500));
    }
    frozen.store(false);
    std::this_thread::sleep_for(std::chrono::milliseconds(50)); // A signal may still be on its way.
    freezing.store(false);
    Log("freezing ended at %lld ms after %ld stops, the main thread %s", SinceStartMs(), freezes.load(),
        waitSeen.load() ? "waits for a surface" : "never asked for a surface");
}

void Hog() {
    pthread_setname_np(pthread_self(), "spark3d-hog");
    volatile unsigned long spin = 0;
    while (starving.load(std::memory_order_relaxed)) {
        spin = spin + 1;
    }
}

} // namespace

void Begin() {
    began = std::chrono::steady_clock::now();
    guiTid.store(gettid());
    struct sigaction action {};
    action.sa_sigaction = OnSignal;
    action.sa_flags = SA_SIGINFO | SA_RESTART;
    sigemptyset(&action.sa_mask);
    sigaction(SIGUSR2, &action, nullptr);
    QLoggingCategory::setFilterRules(QStringLiteral("qt.qpa.window.debug=true"));
    earlier = qInstallMessageHandler(OnMessage);
    std::thread(Watch).detach();
    Step("main() began");
}

void Step(const char* name) {
    char state = '?';
    long long cpuMs = 0;
    std::string thread;
    ThreadState(guiTid.load(), state, cpuMs, thread);
    Log("step: %s, at %lld ms, main thread used %lld ms", name, SinceStartMs(), cpuMs);
}

void WatchEventLoop() {
    auto* timer = new QTimer(qApp);
    QObject::connect(timer, &QTimer::timeout, qApp, []() {
        if (heartbeats.fetch_add(1) == 0) {
            Step("first turn of the event loop");
        }
    });
    timer->start(250);
}

bool GuardWanted() {
    char value[PROP_VALUE_MAX] = {0};
    __system_property_get("debug.spark3d.guard", value);
    return std::atoi(value) > 0;
}

void StarveMainThread() {
    char freeze[PROP_VALUE_MAX] = {0};
    __system_property_get("debug.spark3d.freeze", freeze);
    if (std::atoi(freeze) > 0) {
        Step("stopping the main thread again and again");
        std::thread(Freeze).detach();
        return;
    }
    char value[PROP_VALUE_MAX] = {0};
    __system_property_get("debug.spark3d.starve", value);
    const int hogs = std::atoi(value);
    if (hogs <= 0) {
        return;
    }
    char niceValue[PROP_VALUE_MAX] = {0};
    __system_property_get("debug.spark3d.nice", niceValue);
    const int mainNice = std::atoi(niceValue);
    starving.store(true);
    for (int i = 0; i < hogs; ++i) {
        std::thread(Hog).detach();
    }
    if (mainNice > 0 && setpriority(PRIO_PROCESS, static_cast<id_t>(guiTid.load()), mainNice) != 0) {
        Log("the main thread did not get the priority %d, errno %d", mainNice, errno);
    }
    Step("starving the main thread");
    // Stops once the main thread has used 2.5 s of processor time, has slept for 300 ms on end
    // (it waits for something), or 40 s have gone by.
    std::thread([]() {
        char state = '?';
        long long cpuAtStart = 0;
        long long cpuMs = 0;
        std::string name;
        ThreadState(guiTid.load(), state, cpuAtStart, name);
        const auto start = std::chrono::steady_clock::now();
        int asleep = 0;
        const char* why = "40 s went by";
        while (std::chrono::steady_clock::now() - start < std::chrono::seconds(40)) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            if (!ThreadState(guiTid.load(), state, cpuMs, name)) {
                continue;
            }
            asleep = state == 'S' ? asleep + 1 : 0;
            if (asleep >= 60) {
                why = "the main thread sleeps";
                break;
            }
            if (cpuMs - cpuAtStart > 2500) {
                why = "the main thread used 2.5 s";
                break;
            }
        }
        starving.store(false);
        if (setpriority(PRIO_PROCESS, static_cast<id_t>(guiTid.load()), 0) != 0) {
            Log("the main thread did not get its priority back, errno %d", errno);
        }
        Log("starving ended: %s, at %lld ms, main thread used %lld ms since it began", why, SinceStartMs(),
            cpuMs - cpuAtStart);
    }).detach();
}

} // namespace spark3d::ui::shell::diagnosis
