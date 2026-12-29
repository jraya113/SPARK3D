#include "last_command.hpp"

#include "command_catalog.hpp"
#include "spark3d/ui/shell/command_registry.hpp"

#include <QAction>
#include <QKeyEvent>
#include <QMenu>
#include <QToolButton>

#include <algorithm>

namespace spark3d::ui::desktop {

bool IsWorthRepeating(const std::string& id) {
    static constexpr const char* kKinds[] = {"model.", "asm.", "sketch.", "sheet.", "surface.", "mesh.", "design.", "rocket."};
    return id == "tools.measure" || std::any_of(std::begin(kKinds), std::end(kKinds), [&id](const char* kind) { return id.starts_with(kind); });
}

bool RepeatsWith(const QKeyEvent& key, const QString& last) {
    const bool isEnter = (key.key() == Qt::Key_Return || key.key() == Qt::Key_Enter) && (key.modifiers() & ~Qt::KeypadModifier) == Qt::NoModifier;
    if (!isEnter || last.isEmpty()) {
        return false;
    }
    const auto* command = shell::CommandRegistry::Instance().FindById(last.toStdString());
    return !command || !command->destructive;
}

void RememberButtonsOf(QWidget& tab, const std::shared_ptr<const CommandCatalog>& catalog, QString& last) {
    const auto remember = [catalog, &last](const QString& name) {
        if (catalog->Find(name) && !shell::CommandRegistry::Instance().FindById(name.toStdString())) {
            last = name;
        }
    };
    for (auto* button : tab.findChildren<QToolButton*>()) {
        if (!button->isCheckable()) {
            // The press comes before the command, which can take until its panel is closed.
            QObject::connect(button, &QToolButton::pressed, &tab, [remember, button]() { remember(button->objectName()); });
        }
        for (const auto* menu : button->findChildren<QMenu*>(Qt::FindDirectChildrenOnly)) {
            for (auto* action : menu->actions()) {
                if (!action->isCheckable()) {
                    QObject::connect(action, &QAction::triggered, &tab, [remember, action]() { remember(action->objectName()); });
                }
            }
        }
    }
}

} // namespace spark3d::ui::desktop
