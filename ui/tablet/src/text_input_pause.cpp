#include "spark3d/ui/tablet/text_input_pause.hpp"

#include "keyboard_calls.hpp"

#include <QEvent>
#include <QPlatformSurfaceEvent>
#include <QWindow>

#include <algorithm>
#include <chrono>

namespace spark3d::ui::tablet {

namespace {

/// Qt draws a window at its first QEvent::Expose, and all of them again as soon as the app is active. This leaves time for
/// that on a slow tablet.
constexpr std::chrono::milliseconds kUntilDrawn{500};
/// Lists and hints can open while someone types. They are small and drawn at once.
constexpr std::chrono::milliseconds kUntilHintDrawn{100};

/// On a busy tablet, a second can pass between the opening of a window and its first drawing. Without this limit, a window
/// that is never drawn would keep the keyboard away.
constexpr std::chrono::seconds kUntilExposed{3};

/// Android's animation takes about 0.3 s, and its keyboard asks for the text until then.
constexpr std::chrono::milliseconds kUntilClosed{700};

/// What QWindow says when its focus moves on. Qt passes it to the keyboard.
void TellKeyboard(QObject* focus) {
    if (auto* window = QGuiApplication::focusWindow()) {
        emit window->focusObjectChanged(focus);
    }
}

} // namespace

TextInputPause::TextInputPause(QGuiApplication& app)
    : QObject(&app) {
    drawn_.setSingleShot(true);
    exposed_.setSingleShot(true);
    connect(&drawn_, &QTimer::timeout, this, &TextInputPause::Resume);
    connect(&exposed_, &QTimer::timeout, this, &TextInputPause::Resume);
    connect(&app, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
        away_ = state != Qt::ApplicationActive;
        if (!away_) {
            drawn_.start(kUntilDrawn);
        } else {
            withSurface_.clear(); // Qt gives up the surfaces of all windows, also of hidden ones.
            drawn_.stop();
            exposed_.stop();
            Pause();
        }
    });
    app.installEventFilter(this);
    // Qt tells the keyboard again when a window gets the focus back.
    connect(&app, &QGuiApplication::focusObjectChanged, this, [this](const QObject* focus) {
        if (paused_ && focus) {
            Pause();
        }
    });
}

bool TextInputPause::eventFilter(QObject* watched, QEvent* event) {
    const bool needsSurface = watched->isWindowType() && !withSurface_.contains(watched);
    if (event->type() == QEvent::Show && needsSurface) {
        Pause();
        if (!away_) {
            exposed_.start(kUntilExposed);
        }
    } else if (event->type() == QEvent::Expose && needsSurface && static_cast<const QWindow*>(watched)->isExposed()) {
        withSurface_.insert(watched);
        Pause(); // The surface is made right after this.
        KeepReaderAway();
        exposed_.stop();
        if (!away_) {
            const auto type = static_cast<const QWindow*>(watched)->type();
            const bool isHint = type == Qt::Popup || type == Qt::ToolTip;
            drawn_.start(std::max(isHint ? kUntilHintDrawn : kUntilDrawn, drawn_.remainingTimeAsDuration()));
        }
    } else if (event->type() == QEvent::PlatformSurface &&
               static_cast<const QPlatformSurfaceEvent*>(event)->surfaceEventType() == QPlatformSurfaceEvent::SurfaceAboutToBeDestroyed) {
        withSurface_.remove(watched);
    }
    return QObject::eventFilter(watched, event);
}

void TextInputPause::Pause() {
    paused_ = true;
    TellKeyboard(nullptr);
    AnswerKeyboard();
}

void TextInputPause::Resume() {
    if (paused_ && !drawn_.isActive() && !exposed_.isActive()) {
        paused_ = false;
        TellKeyboard(QGuiApplication::focusObject());
    }
}

void RunWithoutKeyboard(QObject* receiver, const std::function<void()>& action, bool isOpen) {
    if (isOpen) {
        QGuiApplication::inputMethod()->hide();
    }
    QTimer::singleShot(isOpen ? kUntilClosed : std::chrono::milliseconds{0}, receiver, action);
}

} // namespace spark3d::ui::tablet
