#pragma once

#include "picked_file.hpp"

class QComboBox;

namespace spark3d::ui::desktop {

/// Lets the user type a part of an entry in a choice, and offers all entries with it in a list.
///
/// With `inPanel` the list is a part of the window with the choice, not a window of its own. Android's keyboard holds a
/// lock while it hands over a letter, and a window that opens meanwhile needs the same lock, which ends the program.
void SearchWhileTyping(QComboBox& choice, bool inPanel = !kCoreCanOpenPickedFiles);

} // namespace spark3d::ui::desktop
