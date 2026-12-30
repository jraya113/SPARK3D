#pragma once

namespace spark3d::ui::shell {

/// True on phones and on foldables, also while a foldable is open and as wide as a tablet.
[[nodiscard]] bool IsPhone();

/// The tablet's interface is made for a wide screen.
void KeepWide();

/// Sets what Qt reads from the surroundings of the program. Call it once the application has its name.
void PrepareSurroundings();

} // namespace spark3d::ui::shell
