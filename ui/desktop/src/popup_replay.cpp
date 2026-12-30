#include "popup_replay.hpp"

#include <QApplication>
#include <QEvent>
#include <QWidget>

namespace spark3d::ui::desktop {

PopupReplay::PopupReplay(QObject* parent) : QObject(parent) {
    qApp->installEventFilter(this);
}

bool PopupReplay::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::KeyPress && QApplication::activePopupWidget()) {
        // A key in a list beside another one can close both.
        for (auto* window : QApplication::topLevelWidgets()) {
            if (window->isVisible() && window->windowType() == Qt::Popup) {
                window->setAttribute(Qt::WA_NoMouseReplay);
            }
        }
    }
    return QObject::eventFilter(watched, event);
}

} // namespace spark3d::ui::desktop
