#pragma once

namespace spark3d::ui::desktop {

/// Lets documents that use files on another computer in the network ask the user about it. Each
/// computer is asked about once, until the program ends.
void AskAboutServers();

} // namespace spark3d::ui::desktop
