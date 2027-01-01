#pragma once

#include <QObject>
#include <QPointer>
#include <QRect>

#include <functional>

class QApplication;
class QKeyEvent;
class QPushButton;
class QWidget;

namespace spark3d::ui::desktop {

/// Where a dialog goes while the keyboard of a tablet covers the screen from `keyboardTop` down. It
/// is moved up, and only made lower when that is not enough.
[[nodiscard]] QRect AboveKeyboard(const QRect& dialog, int screenTop, int keyboardTop);

/// Qt gives the place of Android's keyboard in pixels of the screen, although windows count in larger units there.
[[nodiscard]] QRect FromPixels(const QRectF& place, double scale);

/// Hands the window in front a press of Android's back button. Returns whether something was there to close. If not, the
/// app should go into the background.
[[nodiscard]] bool PressBack();

/// Makes the dialogs of a program work on a tablet without mouse and keyboard, for as long as this
/// object exists:
/// - A list opens when the finger is lifted. Qt opens it at the touch, and the same finger then
///   closes it again when it is lifted after a moment.
/// - A dialog goes to the top of the screen for typing, or the keyboard would cover its buttons. One that is still too
///   high is made lower. When the keyboard closes, the dialog goes back.
/// - The hint in an empty field with several lines goes while the keyboard underlines a word there.
/// - A button of a dialog, such as OK, acts once the keyboard has closed. A word that the keyboard still underlines then
///   counts, and Qt can open the next window, which ends the program while the keyboard asks for the text.
/// - The mark at the text cursor goes when the finger touches something else.
/// - Android's back button closes the window that is in front: a menu, a dialog, or another one over the main window. In
///   the main window, `goBack` says whether it closed something there.
/// - A dialog gets a frame. Android gives it none, and it has the color of the window below.
class TouchDialogs : public QObject {
public:
    /// Without `isTyping` and `keyboard`, Qt says whether the keyboard is open, and where.
    explicit TouchDialogs(QApplication& app, std::function<bool()> goBack = {}, std::function<bool()> isTyping = {},
                          std::function<QRect()> keyboard = {});

    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void MakeRoomSoon(QWidget* dialog, bool mayOpen);
    void MakeRoom(QWidget* dialog);
    void GoBackSoon();
    void GoBackToPlace();
    /// Whether the key was used up here.
    [[nodiscard]] bool GoBack(QWidget* receiver, QKeyEvent& event);

    /// Whether the event was used up for a button that has to wait for the keyboard.
    [[nodiscard]] bool WaitsForKeyboard(QPushButton& button, const QEvent& event);

    std::function<bool()> goBack_;
    std::function<bool()> isTyping_;
    std::function<QRect()> keyboard_;
    QPointer<QObject> pressed_; // The list or button under the finger
    QPointer<QWidget> closing_; // The window in which the back button went down
    QPointer<QWidget> typing_;  // A dialog that will be moved
    bool mayOpen_ = false;      // Whether the keyboard may be about to open for it
    QPointer<QWidget> moved_;   // A dialog that is higher up or lower because of the keyboard
    int topBefore_ = 0;         // Where it was before
    int heightBefore_ = 0;
};

} // namespace spark3d::ui::desktop
