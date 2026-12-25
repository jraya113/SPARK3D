#pragma once

#include "spark3d/package/file_names.hpp"

#include <QString>

class QWidget;

/// The files of SPARK3D by the endings of their names, see core/package/file_names.hpp.
namespace spark3d::ui::desktop {

[[nodiscard]] package::OwnFile OwnFileOf(const QString& file);
/// A part or an assembly.
[[nodiscard]] bool IsModelFile(const QString& file);
/// The ending that a new file of this kind gets, with the dot.
[[nodiscard]] QString EndingOfNew(package::OwnFile kind);

/// Where the file is now when it was renamed to a new ending, see package::PresentFile.
[[nodiscard]] QString PresentFile(const QString& file);

/// Filters of file dialogs, with the old endings.
[[nodiscard]] QString ModelFilter();
/// The endings of these files as "*.SPARK *.spark3d", for a filter.
[[nodiscard]] QString ModelPatterns();
[[nodiscard]] QString DrawingPatterns();
[[nodiscard]] QString PresentationPatterns();

/// Asks where to save a file of this kind. `suggestion` is a name or a path, whose ending does not matter. A new
/// file always gets the new ending. One that exists with an old ending can be replaced and keeps its name. Empty
/// when the user changed their mind.
[[nodiscard]] QString AskWhereToSave(QWidget* parent, const QString& title, const QString& suggestion, package::OwnFile kind);

/// `name` for a new file of this kind: its ending is replaced when it is one of SPARK3D, and added otherwise.
[[nodiscard]] QString WithEndingOfNew(const QString& name, package::OwnFile kind);

} // namespace spark3d::ui::desktop
