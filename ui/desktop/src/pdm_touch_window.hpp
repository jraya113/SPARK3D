#pragma once

#include "pdm_page.hpp"

#include <QWidget>

#include <utility>
#include <vector>

class QAction;
class QDialog;
class QHBoxLayout;
class QLabel;
class QMenu;
class QString;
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
    /// Without a document, for the app Spark Vault, it has no commands for one, and nothing to go back to.
    PdmTouchWindow(PdmPage& page, QWidget* over, bool hasDocument = true);

    /// Opens the window with the page in it.
    void Open();
    /// Gives the page back to `owner` and hides.
    void GiveBack(QWidget* owner);
    void Say(const QString& text, bool problem);
    /// The menu of the button More, for what a program adds to it.
    [[nodiscard]] QMenu& More() { return *more_; }

private:
    QToolButton* Make(const char* name, const QString& text, const char* icon, QHBoxLayout* bar);
    void AddMenu(bool hasDocument, QHBoxLayout* bar);
    void UpdateCommands();

    PdmPage& page_;
    QVBoxLayout* column_ = nullptr;
    QLabel* message_ = nullptr;
    QMenu* more_ = nullptr;
    std::vector<std::pair<QToolButton*, PdmCommand>> buttons_;
    std::vector<std::pair<QAction*, PdmCommand>> actions_;
};

} // namespace spark3d::ui::desktop
