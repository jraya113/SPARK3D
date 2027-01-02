// Spark Vault as an app for Android tablets and phones.
#include "android_back_button.hpp"
#include "android_device.hpp"
#include "android_screen_size.hpp"
#include "android_surface_guard.hpp"
#include "handed_file.hpp"
#include "phone_vault.hpp"
#include "spark_programs.hpp"
#include "spark3d/ui/desktop/touch_dialogs.hpp"
#include "spark3d/ui/help/plain_labels.hpp"
#include "spark3d/ui/icons/icon_library.hpp"
#include "spark3d/ui/tablet/context_release.hpp"
#include "spark3d/ui/tablet/text_input_pause.hpp"
#include "touch_vault.hpp"

#include <QApplication>
#include <QFileInfo>
#include <QJniObject>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QStandardPaths>
#include <QStyleFactory>
#include <QSurfaceFormat>
#include <QTimer>

#include <algorithm>
#include <functional>

namespace {

using namespace spark3d::ui;
using programs::Program;
using Say = std::function<void(const QString& text, bool problem)>;

/// The name of the program's app on Android. Empty while there is none.
QString PackageOf(Program program) {
    switch (program) {
    case Program::Spark3d:
        return QStringLiteral("org.spark3d.app");
    case Program::SparkBuild:
        return QStringLiteral("org.spark3d.build");
    default:
        return {};
    }
}

QString Copies(const char* name) {
    return QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QLatin1Char('/') + QString::fromLatin1(name);
}

bool StartApp(const QString& package, const vault_app::HandedFile& handed) {
    const QJniObject activity = QNativeInterface::QAndroidApplication::context();
    return QJniObject::callStaticMethod<jboolean>(
        "org/spark3d/vault/VaultActivity", "open", "(Landroid/content/Context;Ljava/lang/String;Ljava/lang/String;Z)Z", activity.object(),
        QJniObject::fromString(package).object<jstring>(), QJniObject::fromString(handed.file).object<jstring>(), static_cast<jboolean>(handed.canChange));
}

/// The other app may change the file only with `mayChange`.
void OpenInApp(const QString& file, bool mayChange, const Say& say) {
    const QString name = QFileInfo(file).fileName();
    const auto programs = programs::ProgramsFor(file);
    if (programs.empty()) {
        say(QApplication::translate("main", "None of Spark Designer, Spark Build and %1 opens %2.").arg(programs::NameOf(Program::Instructor), name), true);
        return;
    }
    const auto hasApp = [](Program program) { return !PackageOf(program).isEmpty(); };
    const auto known = std::ranges::find_if(programs, hasApp);
    if (known == programs.end()) {
        say(QApplication::translate("main", "%1 belongs to %2, which has no Android app yet.").arg(name, programs::NameOf(programs.front())), true);
        return;
    }
    auto handed = vault_app::HandOver(file, Copies("handed over"));
    handed.canChange = handed.canChange && mayChange;
    if (handed.file.isEmpty()) {
        say(handed.problem, true);
    } else if (std::ranges::none_of(programs, [&](Program program) { return hasApp(program) && StartApp(PackageOf(program), handed); })) {
        say(QApplication::translate("main", "%1 is not on this device. Install it to open %2.").arg(programs::NameOf(*known), name), true);
    } else {
        say(handed.note, false);
    }
}

int RunOnPhone(QApplication& app) {
    vault_app::PhoneVault* shown = nullptr;
    vault_app::PhoneVault window(Copies("vault"), [&shown](const QString& file) {
        // Nothing goes back into the vault from a phone.
        OpenInApp(file, false, [&shown](const QString& text, bool) { shown->Say(text); });
    });
    shown = &window;
    const desktop::TouchDialogs touchDialogs(app, [&window]() { return window.GoBack(); });
    window.show();
    return QApplication::exec();
}

int RunOnTablet(QApplication& app) {
    shell::KeepWide();
    vault_app::TouchVault* shown = nullptr;
    vault_app::TouchVault vault([&shown](const QString& file) {
        OpenInApp(file, true, [&shown](const QString& text, bool problem) { shown->Window().Say(text, problem); });
    });
    shown = &vault;
    const desktop::TouchDialogs touchDialogs(app, []() { return false; });
    if (desktop::PdmPage::KnowsVault()) {
        QTimer::singleShot(0, &vault, [&vault]() { vault.Page().Do(desktop::PdmCommand::Connect); });
    }
    return QApplication::exec();
}

} // namespace

int main(int argc, char* argv[]) {
    // The same as in SPARK3D: its touch interface and the objects below are made for OpenGL.
    QQuickWindow::setGraphicsApi(QSGRendererInterface::OpenGL);
    QSurfaceFormat format;
    format.setRenderableType(QSurfaceFormat::OpenGLES);
    format.setVersion(3, 0);
    QSurfaceFormat::setDefaultFormat(format);

    QApplication app(argc, argv);
    shell::AndroidSurfaceGuard surfaceGuard(&app);
    const tablet::ContextRelease contextRelease(app);
    const tablet::TextInputPause textInputPause(app);
    shell::ListenToBackButton();
    shell::TellSizeAfterStart(&app);
    help::KeepLabelsPlain(app);
    app.setApplicationName(QStringLiteral("Spark Vault"));
    app.setApplicationVersion(QStringLiteral(SPARK3D_VERSION));
    app.setWindowIcon(icons::VaultIcon());
    app.setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
    shell::PrepareSurroundings();
    return shell::IsPhone() ? RunOnPhone(app) : RunOnTablet(app);
}
