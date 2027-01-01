#pragma once

#include <QGuiApplication>
#include <QInputMethod>
#include <QObject>
#include <QSet>
#include <QTimer>

#include <functional>

namespace spark3d::ui::tablet {

/// Keeps Android's keyboard away from the text field while the app is in the background and until its windows
/// are drawn again, and while a new window opens, for as long as this object exists.
///
/// When the app comes back, for example from Android's window for files, Qt 6.12 makes the surfaces of its windows
/// again. At that moment the keyboard can ask for the text around the cursor. Both need the same lock, and Qt ends
/// the program when it is taken. Without an object that has the focus, Qt answers the keyboard at once and without
/// the lock. It is not enough to take the focus from the field: the window around it takes its place.
///
/// A window needs a surface too when it opens for the first time, and the keyboard asks just then, because the focus
/// moves. Its last questions from before that are answered first. The keyboard stays open meanwhile. What is typed in this short time is lost.
/// A screen reader needs the lock as well, so it is kept away while a surface is made.
class TextInputPause : public QObject {
public:
    explicit TextInputPause(QGuiApplication& app);

    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void Pause();
    void Resume();

    bool away_ = false; ///< The app is in the background
    bool paused_ = false;
    QTimer drawn_;
    QTimer exposed_;                   ///< A window was opened and is not drawn yet
    QSet<const QObject*> withSurface_; ///< Windows that were drawn since the app was last in front
};

/// Runs `action` once the keyboard is closed, and never inside this call. An action that opens a window would
/// otherwise need a surface while Android closes the keyboard, which asks for the text at that moment too.
/// Nothing runs when `receiver` is gone by then.
void RunWithoutKeyboard(QObject* receiver, const std::function<void()>& action,
                        bool isOpen = QGuiApplication::inputMethod()->isVisible());

} // namespace spark3d::ui::tablet
