#pragma once

#include <QObject>
#include <QPointer>
#include <QRect>

#include <functional>

class QApplication;
class QKeyEvent;
class QWidget;

namespace spark3d::ui::desktop {

/// Where a dialog goes while the keyboard of a tablet covers the screen from `keyboardTop` down. It
/// is moved up, and only made lower when that is not enough.
[[nodiscard]] QRect AboveKeyboard(const QRect& dialog, int screenTop, int keyboardTop);

/// Hands the window in front a press of Android's back button. Returns whether something was there to close. If not, the
/// app should go into the background.
[[nodiscard]] bool PressBack();

/// Makes the dialogs of a program work on a tablet without mouse and keyboard, for as long as this
/// object exists:
/// - A list opens when the finger is lifted. Qt opens it at the touch, and the same finger then
///   closes it again when it is lifted after a moment.
/// - A dialog goes to the top of the screen for typing, or the keyboard would cover its buttons.
/// - The mark at the text cursor goes when the finger touches something else.
/// - Android's back button closes the window that is in front: a menu, a dialog, or another one over the main window. In
///   the main window, `goBack` says whether it closed something there.
/// - A dialog gets a frame. Android gives it none, and it has the color of the window below.
class TouchDialogs : public QObject {
public:
    explicit TouchDialogs(QApplication& app, std::function<bool()> goBack = {});

    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void MakeRoomSoon(QWidget* dialog);
    /// Whether the key was used up here.
    [[nodiscard]] bool GoBack(QWidget* receiver, QKeyEvent& event);

    std::function<bool()> goBack_;
    QPointer<QObject> pressed_; // The list under the finger
    QPointer<QWidget> closing_; // The window in which the back button went down
    QPointer<QWidget> typing_;  // A dialog that will be moved
};

} // namespace spark3d::ui::desktop
