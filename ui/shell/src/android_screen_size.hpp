#pragma once

class QObject;

namespace spark3d::ui::shell {

/// Tells Qt how much place the app has, once Qt's event loop runs. Call it on the main thread.
///
/// Android reports a new size when the screen turns. Qt 6.12 drops these reports until its event loop runs, so a turn while
/// the app starts is lost: Qt keeps the size from before, and the window fills only a part of the screen until the next
/// turn. When Qt knows the size already, this changes nothing.
void TellSizeAfterStart(QObject* application);

} // namespace spark3d::ui::shell
