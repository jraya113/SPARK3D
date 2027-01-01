#pragma once

#include <QObject>
#include <QPoint>
#include <QPointer>

class QLineEdit;
class QMouseEvent;
class QWidget;

namespace spark3d::ui::desktop {

/// Makes clicks into a number field or an open cell of a table select the whole value, so that typing replaces it.
/// Qt marks only the digits up to the decimal point with a double-click, and nothing at all when the clicks of a
/// triple-click arrive a little late.
///
/// The first click and a double-click select everything. So does the third click in a row. A slow second click sets
/// the cursor, and a double-click into a formula selects one word of it.
class WholeValueClicks final : public QObject {
    Q_OBJECT

public:
    /// For all windows of the program. Calling it again changes nothing.
    static void Install();

    /// From now on each click into this field selects all of it, as fingers need it.
    static void AlwaysSelect(QWidget& field);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    explicit WholeValueClicks(QObject* parent) : QObject(parent) {}

    void OnPress(QWidget& field, const QMouseEvent& press);
    void OnRelease(QWidget& field, QLineEdit& line, const QMouseEvent& release);

    QPointer<QWidget> untouched_; // Has the focus, and nobody has clicked or typed in it since
    QPointer<QWidget> clicked_;   // By the last click
    int clicks_ = 0;              // In a row
    bool isDouble_ = false;       // Qt took the last one for the second of a double-click
    quint64 pressedAt_ = 0;       // In ms, by the clock of the events
    QPoint pressedOn_;
};

} // namespace spark3d::ui::desktop
