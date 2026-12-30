#include "command_runner.hpp"

namespace spark3d::ui::desktop {

namespace {

CommandRunner& Runner() {
    static CommandRunner runner = nullptr;
    return runner;
}

} // namespace

void SetCommandRunner(CommandRunner runner) {
    Runner() = runner;
}

void RunCommand(QObject* context, const std::function<void()>& command) {
    if (const CommandRunner runner = Runner()) {
        runner(context, command);
    } else {
        command();
    }
}

} // namespace spark3d::ui::desktop
