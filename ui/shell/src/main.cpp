#include "spark3d/drawing/view_store.hpp"
#include "spark3d/ui/help/plain_labels.hpp"
#include "spark3d/ui/icons/icon_library.hpp"
#include "spark3d/ui/shell/spark_shell_window.hpp"
#include "spark3d/ui/shell/startup_options.hpp"

#ifdef SPARK3D_HAS_PHONE
#include "spark3d/ui/phone/phone_model.hpp"
#include "spark3d/ui/phone/phone_window.hpp"
#endif
#ifdef SPARK3D_HAS_VAULT
#include "spark3d/ui/vault/vault_viewer.hpp"
#endif
#ifdef Q_OS_ANDROID
#include "android_back_button.hpp"
#include "android_surface_guard.hpp"
#include "spark3d/ui/desktop/touch_dialogs.hpp"
#include "spark3d/ui/tablet/context_release.hpp"
#include "spark3d/ui/tablet/fill_screen.hpp"
#include "spark3d/ui/tablet/text_input_pause.hpp"
#endif

#include <QApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QStandardPaths>
#include <QStyleFactory>
#include <QSurfaceFormat>
#include <QTimer>
#include <QUrl>
#include <QtGlobal>
#ifdef Q_OS_ANDROID
#include <QCoreApplication>
#include <QJniObject>
#endif
#if !defined(Q_OS_ANDROID) && !defined(Q_OS_IOS)
#include <QVTKOpenGLNativeWidget.h>
#endif

#include <cmath>
#include <filesystem>
#include <iostream>
#include <string>

namespace {

#if defined(Q_OS_ANDROID) && defined(SPARK3D_HAS_PHONE)
/// True on phones and on foldables, also while a foldable is open and as wide as a tablet.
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
#endif

#ifdef Q_OS_ANDROID
/// The tablet's interface is made for a wide screen. Called before the window is made, which takes seconds, so that Android
/// has turned the screen before the window opens.
void KeepWide() {
    constexpr jint kSensorLandscape = 6; // ActivityInfo.SCREEN_ORIENTATION_SENSOR_LANDSCAPE
    QJniObject activity = QNativeInterface::QAndroidApplication::context();
    if (activity.isValid() && QNativeInterface::QAndroidApplication::isActivityContext()) {
        activity.callMethod<void>("setRequestedOrientation", "(I)V", kSensorLandscape);
    }
}
#endif

} // namespace

int main(int argc, char* argv[]) {
    // CRITICAL on Windows: QQuickWidget defaults to D3D11, which is incompatible with
    // QOpenGLWidget / QVTKOpenGLNativeWidget and causes a SOLID BLACK 3D viewport!
    // Force Qt Quick's RHI scene graph onto OpenGL on ALL platforms.
    QQuickWindow::setGraphicsApi(QSGRendererInterface::OpenGL);

#if defined(Q_OS_ANDROID) || defined(Q_OS_IOS)
    // GLES 3.0 + Qt Quick OpenGL scene graph for QQuickVTKItem.
    QSurfaceFormat fmt;
    fmt.setRenderableType(QSurfaceFormat::OpenGLES);
    fmt.setMajorVersion(3);
    fmt.setMinorVersion(0);
    fmt.setDepthBufferSize(24);
    fmt.setStencilBufferSize(8);
    QSurfaceFormat::setDefaultFormat(fmt);
#else
    // Required by VTK's QVTKOpenGLNativeWidget on desktop OpenGL.
    // Disable MSAA samples on the default Qt FBO to avoid black frames on Windows 11 GPUs/RDP.
    QSurfaceFormat fmt = QVTKOpenGLNativeWidget::defaultFormat();
    fmt.setSamples(0);
    QSurfaceFormat::setDefaultFormat(fmt);
#endif

    QApplication app(argc, argv);
#ifdef Q_OS_ANDROID
    // Qt can miss the surface that Android makes for a window, and then waits for it for ever.
    spark3d::ui::shell::AndroidSurfaceGuard surfaceGuard(&app);
    // And a file from another app may be drawn while the app is still coming back.
    const spark3d::ui::tablet::ContextRelease contextRelease(app);
    // The keyboard may ask for text at that moment too.
    const spark3d::ui::tablet::TextInputPause textInputPause(app);
    spark3d::ui::shell::ListenToBackButton();
#endif
    spark3d::ui::help::KeepLabelsPlain(app);
    app.setApplicationName(QStringLiteral("SPARK3D"));
#ifdef Q_OS_ANDROID
    // Android has no /tmp, and a picked file is opened and saved through a temporary copy. Qt's start in
    // Java already names this folder, but the program must not depend on that arriving here.
    if (const QString cache = QStandardPaths::writableLocation(QStandardPaths::CacheLocation); !cache.isEmpty() && QDir().mkpath(cache)) {
        qputenv("TMPDIR", QFile::encodeName(cache));
    }
    // Keyboards such as Gboard hold a word back until it is finished, even where a field asks for each letter at once
    // with ImhNoPredictiveText. Lists that search while someone types would then lag behind. Qt has this way around it.
    qputenv("QT_ANDROID_ENABLE_WORKAROUND_TO_DISABLE_PREDICTIVE_TEXT", "1");
#endif
    app.setWindowIcon(spark3d::ui::icons::AppIcon());
    app.setApplicationVersion(QStringLiteral(SPARK3D_VERSION));
#ifdef Q_OS_LINUX
    app.setDesktopFileName(QStringLiteral("spark3d")); // Links the window to its icon in the menu.
#endif

    // Fusion looks the same everywhere and follows the palette that the desktop workspace sets, so
    // Windows 11 Dark Mode never renders unreadable text inside docks, trees, or dialogs.
    app.setStyle(QStyleFactory::create(QStringLiteral("Fusion")));

    bool selfTest = false;
    for (int i = 1; i < argc; ++i) {
        if (std::string(argv[i]) == "--self-test") {
            selfTest = true;
        }
    }

    // Drawings that did not change open without working out their lines again.
    if (const QString cache = QStandardPaths::writableLocation(QStandardPaths::CacheLocation); !cache.isEmpty() && !selfTest) {
        spark3d::drawing::KeepViewsIn(std::filesystem::path((cache + QStringLiteral("/views")).toStdU16String()));
    }

#ifdef SPARK3D_HAS_PHONE
    bool phone = false;
#ifdef Q_OS_ANDROID
    phone = IsPhone();
#else
    // Shows the phone's interface on a computer, to try it out.
    phone = QCoreApplication::arguments().contains(QStringLiteral("--phone"));
#endif
    if (phone) {
#ifdef SPARK3D_HAS_VAULT
        // The start screen uses it as long as the window exists, so it has to come first.
        spark3d::ui::vault::VaultViewer vault(
            QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/vault"));
#endif
        spark3d::ui::phone::PhoneWindow window;
#ifdef Q_OS_ANDROID
        // Closes About too, which is a window of its own.
        const spark3d::ui::desktop::TouchDialogs touchDialogs(app, [&window]() { return window.GoBack(); });
#endif
#ifdef SPARK3D_HAS_VAULT
        window.SetVault(&vault, QUrl(QStringLiteral("qrc:/spark3d/ui/vault/qml/VaultPage.qml")));
        QObject::connect(&vault, &spark3d::ui::vault::VaultViewer::FilesReady, &window,
                         [&window](const QStringList& files) { window.Model()->Open(files); });
#endif
#ifdef SPARK3D_HAS_VAULT
        QObject::connect(&vault, &spark3d::ui::vault::VaultViewer::ClientFileWanted, &vault, [&vault]() {
            vault.UseClientFile(QFileDialog::getOpenFileName(nullptr, QCoreApplication::translate("main", "Google client file")));
        }, Qt::QueuedConnection); // The picker must not start inside the tap that asked for it.
#endif
        // A file that another app opens with this one arrives as such an address.
        QDesktopServices::setUrlHandler(QStringLiteral("content"), &window, "OpenUrl");
        window.show();
#ifdef Q_OS_ANDROID
        const spark3d::ui::tablet::FillScreen fillScreen(window);
#endif
        return app.exec();
    }
#endif

#ifdef Q_OS_ANDROID
    KeepWide();
#endif
    spark3d::ui::shell::SparkShellWindow window;
#ifdef Q_OS_ANDROID
    const spark3d::ui::desktop::TouchDialogs touchDialogs(app, [&window]() { return window.GoBack(); });
    QDesktopServices::setUrlHandler(QStringLiteral("content"), &window, "OpenUrl");
#endif
#ifdef Q_OS_IOS
    // iPadOS starts the app in the background, where drawing is not allowed. A window shown that
    // early never gets a working graphics context and stays black, so wait for the foreground.
    if (QGuiApplication::applicationState() == Qt::ApplicationSuspended) {
        QObject::connect(&app, &QGuiApplication::applicationStateChanged, &window,
                         [&window](Qt::ApplicationState state) {
                             if (state != Qt::ApplicationSuspended && !window.isVisible()) {
                                 window.show();
                             }
                         });
    } else {
        window.show();
    }
#else
    window.show();
#endif
#ifdef Q_OS_ANDROID
    const spark3d::ui::tablet::FillScreen fillScreen(window);
#endif

    if (!selfTest) {
        QTimer::singleShot(0, &window, [&window]() { window.OfferRecovery(); });
    }

    QString startFile;
#if !defined(Q_OS_ANDROID) && !defined(Q_OS_IOS)
    startFile = spark3d::ui::shell::FileToOpen(QCoreApplication::arguments());
    if (!startFile.isEmpty()) {
        // After the window is on screen, so that a message about the file has something to sit on.
        QTimer::singleShot(0, &window, [&window, startFile]() { window.OpenUrl(QUrl::fromLocalFile(startFile)); });
    }
#endif
    if (startFile.isEmpty() && !selfTest) {
        window.ShowStartPage();
    }

    if (selfTest) {
        if (startFile.isEmpty()) {
            window.AddTestSolid();
        }
        QTimer::singleShot(300, &app, [&]() {
            const bool fileOpened = startFile.isEmpty() ||
                                    window.windowTitle().startsWith(QFileInfo(startFile).completeBaseName());
            const auto camBefore = window.Viewport()->CaptureCameraState();
            const auto bodiesBefore = window.Session().ListBodies().size();

            // Verify live Desktop -> Tablet -> Desktop switch preserves camera & document.
            window.ToggleMode();
            const auto camTablet = window.Viewport()->CaptureCameraState();
            window.ToggleMode();
            const auto camAfter = window.Viewport()->CaptureCameraState();

            const bool camPreserved =
                std::abs(camBefore.position[0] - camTablet.position[0]) < 1.0e-3 &&
                std::abs(camBefore.position[0] - camAfter.position[0]) < 1.0e-3 &&
                std::abs(camBefore.focalPoint[2] - camAfter.focalPoint[2]) < 1.0e-3;
            const bool docPreserved = window.Session().ListBodies().size() == bodiesBefore;

            // Verify picking center pixel hits the solid.
            const int cx = window.Viewport()->width() / 2;
            const int cy = window.Viewport()->height() / 2;
            const auto sel = window.Viewport()->PickAtPixel(cx, cy);

            std::cout << "SELF_TEST size=" << window.Viewport()->width() << "x"
                      << window.Viewport()->height() << " dpr=" << window.Viewport()->devicePixelRatioF()
                      << " camPos=(" << camAfter.position[0] << "," << camAfter.position[1] << "," << camAfter.position[2] << ")"
                      << " camFp=(" << camAfter.focalPoint[0] << "," << camAfter.focalPoint[1] << "," << camAfter.focalPoint[2] << ")"
                      << " camPreserved=" << camPreserved
                      << " docPreserved=" << docPreserved
                      << " fileOpened=" << fileOpened
                      << " pickedKind=" << static_cast<int>(sel.kind)
                      << " pickedLabel=" << sel.label << std::endl;

            const bool ok = camPreserved && docPreserved && fileOpened &&
                            sel.kind != spark3d::viewport::SelectionKind::None;
            app.exit(ok ? 0 : 1);
        });
    }

    return app.exec();
}
