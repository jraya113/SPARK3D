#include "spark3d/ui/tablet/fill_screen.hpp"

#include <QScreen>
#include <QTimer>
#include <QWidget>
#include <QWindow>

namespace spark3d::ui::tablet {

FillScreen::FillScreen(QWidget& window)
    : QObject(nullptr),
      window_(window) {
    connect(window.screen(), &QScreen::availableGeometryChanged, this, &FillScreen::CheckSoon);
    CheckSoon();
}

/// First Qt finishes what it does itself about the new size.
void FillScreen::CheckSoon() {
    QTimer::singleShot(0, this, &FillScreen::Check);
}

void FillScreen::Check() {
    auto* window = window_.windowHandle();
    if (!window || !window_.isVisible() || !window_.isMaximized()) {
        return;
    }
    const QRect place = window->screen()->availableGeometry();
    if (place.isValid() && window->geometry() != place) {
        window->setGeometry(place);
    }
}

} // namespace spark3d::ui::tablet
