#pragma once

class QPoint;
class QWidget;

namespace spark3d::ui::desktop {

class PdmPage;

/// The menu for the right mouse button on the selected files of the list, with what can be done with them now.
/// `list` is what was clicked, and `at` the place in it.
void ShowPdmFileMenu(PdmPage& page, QWidget& list, const QPoint& at);

} // namespace spark3d::ui::desktop
