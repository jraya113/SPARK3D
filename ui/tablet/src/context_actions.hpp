#pragma once

// The commands that the tablet offers for what is selected.

#include "spark3d/document/command_session.hpp"
#include "spark3d/ui/tablet/live_edit.hpp"
#include "spark3d/viewport/viewport_types.hpp"

#include <QString>
#include <QVariantList>

#include <string>
#include <vector>

namespace spark3d::ui::tablet {

/// What decides which commands fit.
struct ActionScene {
    const document::ICommandSession& session;
    const std::vector<viewport::SelectionInfo>& items;
    const std::string& sketchId;
    const std::string& datumId;
    EditKind activeEdit = EditKind::None;
    bool viewOnly = false;
    bool hasHost = false; // Commands of the desktop are there too.
};

/// As the QML interface reads them, see MenuEntry.
[[nodiscard]] QVariantList ContextActions(const ActionScene& scene);

/// The edit that a command starts, or None when it is another command.
[[nodiscard]] EditKind EditOf(const QString& command);

/// Whether all of the selected faces are flat or round, so that they can move in or out.
[[nodiscard]] bool CanOffset(const document::ICommandSession& session, const std::vector<viewport::SelectionInfo>& items);

} // namespace spark3d::ui::tablet
