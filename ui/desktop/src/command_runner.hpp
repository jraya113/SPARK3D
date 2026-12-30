#pragma once

#include <functional>

class QObject;

namespace spark3d::ui::desktop {

/// Runs what a button of the ribbon starts. `context` lives as long as the command may still wait.
using CommandRunner = void (*)(QObject* context, const std::function<void()>& command);

/// Without a runner, commands run at once. The workspace sets one that first closes the open panel.
void SetCommandRunner(CommandRunner runner);
void RunCommand(QObject* context, const std::function<void()>& command);

} // namespace spark3d::ui::desktop
