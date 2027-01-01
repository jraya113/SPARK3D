#pragma once

// What the files of the panels of commands share.

#include "parameter_dialog.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QPointer>
#include <QWidget>

namespace spark3d::ui::desktop::detail {

inline constexpr int kWidth = 290;

struct PanelState {
    QPointer<ParameterDialog> open;
    QPointer<QWidget> host;
    bool atRightEdge = false;
    bool repeat = false; // The user pressed "+"
};

[[nodiscard]] inline PanelState& State() {
    static PanelState state;
    return state;
}

/// The window that the panel belongs to.
[[nodiscard]] inline const DesktopWorkspace* WorkspaceOf(const QWidget* widget) {
    for (; widget; widget = widget->parentWidget()) {
        if (const auto* workspace = qobject_cast<const DesktopWorkspace*>(widget)) {
            return workspace;
        }
    }
    return nullptr;
}

} // namespace spark3d::ui::desktop::detail
