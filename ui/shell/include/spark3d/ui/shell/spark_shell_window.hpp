#pragma once

#include "spark3d/document/document_session.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QMainWindow>

class QStackedWidget;
class QUrl;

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

    /// Offers what a crash left. Call it once the window is on screen.
    void OfferRecovery();
    /// Looks for a new version when it is time, and opens what an update has closed.
    void StartUpdates();
    /// What the desktop shows when no file was opened with the program.
    void ShowStartPage();

    /// Closes what is open over the model in Tablet mode. Returns false when nothing is.
    bool GoBack();

    /// A block for the self test to look at and pick.
    void AddTestSolid();

public slots:
    /// A file that another app opens with this one. Asks first when changes are not saved.
    void OpenUrl(const QUrl& url);

protected:
    void closeEvent(QCloseEvent* event) override;

private:
    void SyncAllViews();

    document::DocumentSession session_;
    viewport::ViewportWidget* viewport_ = nullptr;
    desktop::DesktopWorkspace* desktop_ = nullptr;
    tablet::TabletWorkspace* tablet_ = nullptr;
    QStackedWidget* stack_ = nullptr;
    UiMode mode_ = UiMode::Desktop;
};

} // namespace spark3d::ui::shell
