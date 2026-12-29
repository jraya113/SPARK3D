#pragma once

#include "spark3d/package/file_names.hpp"

#include <QString>

class QWidget;

/// The files of SPARK3D, see core/package/file_names.hpp.
namespace spark3d::ui::desktop {

/// Looks into the file when its name does not say it. Any when there is no such file.
[[nodiscard]] package::OwnFile OwnFileOf(const QString& file);
/// A part or an assembly, or a file that can be one.
[[nodiscard]] bool IsModelFile(const QString& file);
/// The ending that every new file gets, with the dot.
[[nodiscard]] QString EndingOfNew();
/// Where a file with an old ending goes that has something of this kind inside. The name says the kind as well when
/// another file has the plain name. Empty when that is taken too, or when links to the old name would find the other file.
[[nodiscard]] QString NewNameFor(const QString& file, package::OwnFile kind);

/// Where the file is now when it was renamed to a new ending, see package::PresentFile.
[[nodiscard]] QString PresentFile(const QString& file);

/// Filters of file dialogs, with the old endings.
[[nodiscard]] QString ModelFilter();
/// The endings of these files as "*.SPARK *.spark3d", for a filter.
[[nodiscard]] QString ModelPatterns();
[[nodiscard]] QString DrawingPatterns();
[[nodiscard]] QString PresentationPatterns();

/// Asks where to save a file of this kind. `suggestion` is a name or a path, whose ending does not matter. A new
/// file always gets the new ending, and the suggested name says the kind when a file of another kind has the plain name. One that exists with an old ending can be replaced and keeps its name. Empty
/// when the user changed their mind.
[[nodiscard]] QString AskWhereToSave(QWidget* parent, const QString& title, const QString& suggestion, package::OwnFile kind);

/// `name` for a new file: its ending is replaced when it is one of SPARK3D, and added otherwise.
[[nodiscard]] QString WithEndingOfNew(const QString& name);

} // namespace spark3d::ui::desktop
