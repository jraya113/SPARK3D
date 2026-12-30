#pragma once

#include <QObject>

class QWidget;

namespace spark3d::ui::tablet {

/// Keeps the main window as large as the place that Android gives the app.
///
/// Qt resizes a maximized window itself when the screen turns. But Android can turn the screen while Qt opens the window,
/// and Qt then puts the size from before the turn back. The app would draw only a part of the screen until the next turn.
class FillScreen : public QObject {
public:
    /// `window` is shown already, and it lives longer than this object.
    explicit FillScreen(QWidget& window);

private:
    void CheckSoon();
    void Check();

    QWidget& window_;
};

} // namespace spark3d::ui::tablet
