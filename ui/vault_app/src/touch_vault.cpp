#include "touch_vault.hpp"

#include "colors.hpp"
#include "spark3d/ui/help/about_window.hpp"
#include "spark3d/ui/help/manual_window.hpp"
#include "spark3d/ui/help/program.hpp"
#include "theme.hpp"
#include "vault_host.hpp"

#include <QAction>
#include <QMenu>

#include <utility>

namespace spark3d::ui::vault_app {

TouchVault::TouchVault(std::function<void(const QString& file)> open) {
    help::SetProgram(help::Program::SparkVault);
    auto page = std::make_unique<desktop::PdmPage>(HostWithoutDocument(std::move(open)), nullptr);
    window_ = std::make_unique<desktop::PdmTouchWindow>(*page, nullptr, false);
    auto& menu = window_->More();
    menu.addSeparator();
    auto* dark = menu.addAction(tr("Dark Colors"));
    dark->setObjectName(QStringLiteral("vaultDarkButton"));
    dark->setCheckable(true);
    dark->setChecked(WantsDark());
    connect(dark, &QAction::toggled, this, [this](bool on) {
        RememberDark(on);
        ApplyColors(*window_, on ? desktop::ThemeName::Dark : desktop::ThemeName::Light);
        window_->Say({}, false); // It keeps the color that it was written with.
    });
    menu.addAction(tr("Manual"), this, []() { help::OpenManual(); })->setObjectName(QStringLiteral("vaultManualButton"));
    menu.addAction(tr("About Spark Vault"), this, []() { help::OpenAbout(); })->setObjectName(QStringLiteral("vaultAboutButton"));
    ApplyColors(*window_, dark->isChecked() ? desktop::ThemeName::Dark : desktop::ThemeName::Light);
    window_->Open(); // Takes the page.
    page_ = page.release();
}

} // namespace spark3d::ui::vault_app
