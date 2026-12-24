#pragma once

#include <QWidget>

namespace spark3d::ui::desktop {

/// Digits to tap. They go to whatever has the focus in the window, like those of a keyboard.
class TouchKeys final : public QWidget {
    Q_OBJECT

public:
    explicit TouchKeys(QWidget* parent);
};

} // namespace spark3d::ui::desktop
