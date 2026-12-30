#include "touch_vault.hpp"

#include "spark3d/ui/icons/icon_library.hpp"
#include "theme.hpp"
#include "vault_host.hpp"

#include <QApplication>

#include <utility>

namespace spark3d::ui::vault_app {

TouchVault::TouchVault(std::function<void(const QString& file)> open) {
    desktop::SetCurrentTheme(false);
    icons::SetDesktopIconTheme(icons::IconTheme::DesktopLight);
    QApplication::setPalette(desktop::PaletteOf(desktop::CurrentTheme()));
    auto page = std::make_unique<desktop::PdmPage>(HostWithoutDocument(std::move(open)), nullptr);
    window_ = std::make_unique<desktop::PdmTouchWindow>(*page, nullptr, false);
    window_->setStyleSheet(desktop::WorkspaceStyle(desktop::CurrentTheme()));
    window_->Open(); // Takes the page.
    page_ = page.release();
}

} // namespace spark3d::ui::vault_app
