#pragma once

#include "spark3d/document/document_session.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QMainWindow>

class QLabel;
class QPushButton;
class QStackedWidget;
class QToolBar;

namespace spark3d::ui::desktop {
class DesktopWorkspace;
}
namespace spark3d::ui::tablet {
class TabletWorkspace;
}

namespace spark3d::ui::shell {

enum class UiMode {
    Desktop,
    Tablet,
};

/// Shared Qt 6 application host owning a single DocumentSession and a single
/// ViewportWidget, allowing live Desktop (Inventor) <-> Tablet (Shapr3D) switching
/// without reloading the CAD document or losing VTK camera state.
class SparkShellWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit SparkShellWindow(QWidget* parent = nullptr);

    void SetMode(UiMode mode);
    void ToggleMode();
    [[nodiscard]] UiMode CurrentMode() const noexcept { return mode_; }

    [[nodiscard]] document::DocumentSession& Session() noexcept { return session_; }
    [[nodiscard]] viewport::ViewportWidget* Viewport() const noexcept { return viewport_; }

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    void SeedTestSolid();
    void SyncAllViews();
    void BuildTopBar();

    document::DocumentSession session_;
    viewport::ViewportWidget* viewport_ = nullptr;
    desktop::DesktopWorkspace* desktop_ = nullptr;
    tablet::TabletWorkspace* tablet_ = nullptr;
    QStackedWidget* stack_ = nullptr;
    QToolBar* topBar_ = nullptr;
    QPushButton* modeSwitchBtn_ = nullptr;
    QLabel* titleLabel_ = nullptr;
    UiMode mode_ = UiMode::Desktop;
};

} // namespace spark3d::ui::shell
