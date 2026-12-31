#include "touch_vault.hpp"

#include "colors.hpp"
#include "vault_host.hpp"

#include <QAction>
#include <QMenu>

#include <utility>

namespace spark3d::ui::vault_app {

TouchVault::TouchVault(std::function<void(const QString& file)> open) {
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
        ApplyColors(*window_, on);
        window_->Say({}, false); // It keeps the color that it was written with.
    });
    ApplyColors(*window_, dark->isChecked());
    window_->Open(); // Takes the page.
    page_ = page.release();
}

} // namespace spark3d::ui::vault_app
