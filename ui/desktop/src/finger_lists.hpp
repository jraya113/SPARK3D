#pragma once

class QAbstractItemView;
class QAbstractScrollArea;

namespace spark3d::ui::desktop {

/// With `on`, a finger that moves over the list scrolls it, and only a tap selects, opens or folds a row.
///
/// Qt's lists take a moving finger for a mouse with its button down. They then mark every row that the finger passes, and
/// near their border they scroll by themselves, against the finger. Without `on`, the list is one for a mouse again.
void UseByFinger(QAbstractItemView& list, bool on = true);

/// Lets a finger scroll the area. After a flick, it glides on the way that the finger went.
void ScrollByFinger(QAbstractScrollArea& area);

} // namespace spark3d::ui::desktop
