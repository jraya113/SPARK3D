#pragma once

#include <QGuiApplication>
#include <QObject>
#include <QTimer>

namespace spark3d::ui::tablet {

/// Keeps Android's keyboard away from the text field while the app is in the background and until its windows
/// are drawn again, for as long as this object exists.
///
/// When the app comes back, for example from Android's window for files, Qt 6.12 makes the surfaces of its windows
/// again. At that moment the keyboard can ask for the text around the cursor. Both need the same lock, and Qt ends
/// the program when it is taken. Without an object that has the focus, Qt answers the keyboard at once and without
/// the lock. It is not enough to take the focus from the field: the window around it takes its place.
class TextInputPause : public QObject {
public:
    explicit TextInputPause(QGuiApplication& app);

private:
    void Pause();
    void Resume();

    bool paused_ = false;
    QTimer drawn_;
};

} // namespace spark3d::ui::tablet
