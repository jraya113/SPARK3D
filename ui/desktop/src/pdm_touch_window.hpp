#pragma once

#include "pdm_page.hpp"

#include <QWidget>

#include <utility>
#include <vector>

class QAction;
class QDialog;
class QLabel;
class QToolButton;
class QVBoxLayout;

namespace spark3d::ui::desktop {

/// Makes the lists of a dialog wide enough for their headings, and good for fingers if it belongs to a PdmTouchWindow.
void FitLists(QDialog& dialog);

/// The Spark Vault page for fingers: a window of its own over the tablet interface, with the commands of the Spark Vault tab
/// in a bar at the top. The page itself is the one of the desktop, lent while the window is in use.
class PdmTouchWindow final : public QWidget {
    Q_OBJECT

public:
    PdmTouchWindow(PdmPage& page, QWidget* over);

    /// Opens the window with the page in it.
    void Open();
    /// Gives the page back to `owner` and hides.
    void GiveBack(QWidget* owner);
    void Say(const QString& text, bool problem);

private:
    void UpdateCommands();

    PdmPage& page_;
    QVBoxLayout* column_ = nullptr;
    QLabel* message_ = nullptr;
    std::vector<std::pair<QToolButton*, PdmCommand>> buttons_;
    std::vector<std::pair<QAction*, PdmCommand>> actions_;
};

} // namespace spark3d::ui::desktop
