#pragma once

#include <QObject>

namespace spark3d::ui::desktop {

/// Lets a second click on a button close its list, also after a list was closed with a key.
///
/// When a list closes, Qt notes that the click beside it still has to reach what lies below. After a key there is no
/// such click, and the note stays until the next list closes. The click that closes that one then opens it again.
/// So this tells the open lists before each key that nothing is to be passed on. The next mouse event takes it back.
class PopupReplay final : public QObject {
    Q_OBJECT

public:
    /// Works for all windows of the program, as long as `parent` lives.
    explicit PopupReplay(QObject* parent);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
};

} // namespace spark3d::ui::desktop
