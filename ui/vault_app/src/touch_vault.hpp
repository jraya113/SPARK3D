#pragma once

#include "pdm_page.hpp"
#include "pdm_touch_window.hpp"

#include <QObject>

#include <functional>
#include <memory>

namespace spark3d::ui::vault_app {

/// Spark Vault on a tablet: the page of the vault in a window for fingers, without a model behind it.
class TouchVault final : public QObject {
    Q_OBJECT

public:
    /// `open` shows a file in another app.
    explicit TouchVault(std::function<void(const QString& file)> open);

    void Show() { window_->Open(); }
    [[nodiscard]] desktop::PdmPage& Page() { return *page_; }
    [[nodiscard]] desktop::PdmTouchWindow& Window() { return *window_; }

private:
    desktop::PdmPage* page_ = nullptr; // Belongs to the window once that is open
    std::unique_ptr<desktop::PdmTouchWindow> window_;
};

} // namespace spark3d::ui::vault_app
