#include "spark3d/ui/tablet/text_input_pause.hpp"

#include <QWindow>

#include <chrono>

namespace spark3d::ui::tablet {

namespace {

/// Qt draws the windows as soon as the app is active. This leaves time for all of them on a slow tablet.
constexpr std::chrono::milliseconds kUntilDrawn{500};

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
    drawn_.setInterval(kUntilDrawn);
    connect(&drawn_, &QTimer::timeout, this, &TextInputPause::Resume);
    connect(&app, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
        if (state == Qt::ApplicationActive) {
            drawn_.start();
        } else {
            drawn_.stop();
            Pause();
        }
    });
    // Qt tells the keyboard again when a window gets the focus back.
    connect(&app, &QGuiApplication::focusObjectChanged, this, [this](const QObject* focus) {
        if (paused_ && focus) {
            Pause();
        }
    });
}

void TextInputPause::Pause() {
    paused_ = true;
    TellKeyboard(nullptr);
}

void TextInputPause::Resume() {
    if (paused_) {
        paused_ = false;
        TellKeyboard(QGuiApplication::focusObject());
    }
}

} // namespace spark3d::ui::tablet
