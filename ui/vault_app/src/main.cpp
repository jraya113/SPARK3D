#include "spark3d/ui/desktop/app_image.hpp"
#include "spark3d/ui/help/plain_labels.hpp"
#include "spark3d/ui/icons/icon_library.hpp"
#include "vault_window.hpp"

#include <QApplication>
#include <QStyleFactory>
#include <QTimer>

#include <iostream>

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    spark3d::ui::help::KeepLabelsPlain(app);
    app.setOrganizationName(QString()); // Folders of its own, by the name of the program
    app.setApplicationName(QStringLiteral("Spark Vault"));
    app.setApplicationVersion(QStringLiteral(SPARK3D_VERSION));
    app.setWindowIcon(spark3d::ui::icons::VaultIcon());
#ifdef Q_OS_LINUX
    app.setDesktopFileName(QStringLiteral("spark-vault")); // Links the window to its icon in the menu.
#endif
    app.setStyle(QStyleFactory::create(QStringLiteral("Fusion")));

    spark3d::ui::vault_app::VaultWindow window;
    window.show();
    if (app.arguments().contains(QStringLiteral("--self-test"))) {
        QTimer::singleShot(300, &app, [&]() {
            const bool ok = window.isVisible() && window.Page().Can(spark3d::ui::desktop::PdmCommand::Connect);
            std::cout << "SELF_TEST vault window=" << window.width() << "x" << window.height() << " ready=" << ok << std::endl;
            app.exit(ok ? 0 : 1);
        });
        return app.exec();
    }
    QTimer::singleShot(0, &window, [&window]() {
        spark3d::ui::desktop::OfferMenuEntry(&window);
        if (spark3d::ui::desktop::PdmPage::KnowsVault()) {
            window.Page().Do(spark3d::ui::desktop::PdmCommand::Connect);
        }
    });
    return app.exec();
}
