#pragma once

namespace spark3d::ui::tablet {

/// Whether a finger touched the program last, and no mouse or pen has moved since.
///
/// Qt Quick remembers where the last finger was. When a list scrolls below that place, it tells the icon there that a
/// mouse rests on it, although no mouse moved. Starts to watch with the first call.
bool FingerWasLast();

} // namespace spark3d::ui::tablet
