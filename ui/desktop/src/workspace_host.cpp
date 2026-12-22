#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QTabWidget>
#include <QToolButton>

namespace spark3d::ui::desktop {

std::vector<shell::HostCommand> DesktopWorkspace::Commands() const {
    std::vector<shell::HostCommand> out;
    for (int i = 0; i < ribbon_->count(); ++i) {
        if (i == sketchTabIndex_) {
            continue; // These only work while a sketch is open.
        }
        for (const auto* button : ribbon_->widget(i)->findChildren<QToolButton*>()) {
            if (button->objectName().isEmpty() || !button->isEnabledTo(ribbon_->widget(i))) {
                continue;
            }
            out.push_back({button->objectName().toStdString(),
                           button->text().simplified().toStdString(),
                           ribbon_->tabText(i).toStdString()});
        }
    }
    return out;
}

bool DesktopWorkspace::RunCommand(const std::string& name) {
    if (name.find('.') != std::string::npos) {
        ExecuteRegistryCommand(QString::fromStdString(name));
        return true;
    }
    auto* button = ribbon_->findChild<QToolButton*>(QString::fromStdString(name));
    if (!button || !button->isEnabledTo(ribbon_)) {
        return false;
    }
    button->click();
    return true;
}

} // namespace spark3d::ui::desktop
