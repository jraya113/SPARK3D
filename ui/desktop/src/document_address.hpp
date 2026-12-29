#pragma once

#include "spark3d/package/manifest.hpp"

#include <QString>

/// A file can hold several documents, and each has an address that looks like a path, such as
/// "/work/Pump.SPARK/parts/Shaft.SPARK", see core/package/documents.hpp. QFileInfo knows nothing of those inside.
namespace spark3d::ui::desktop {

/// The file on the disk that holds this document, which can be the document itself.
[[nodiscard]] QString FileWith(const QString& document);
/// The folder on the disk with that file. Files that the document uses are named from here.
[[nodiscard]] QString FolderWith(const QString& document);
[[nodiscard]] bool IsInsideFile(const QString& document);
/// Whether the document, or any other file, is there.
[[nodiscard]] bool IsThere(const QString& document);
/// The address for a new document in the file that holds `beside`, with a number when the name is taken.
[[nodiscard]] QString NewPlaceIn(const QString& beside, package::Kind kind, const QString& name);
/// Whether the file belongs to a vault. Its working copies are files like all others.
[[nodiscard]] bool IsInVault(const QString& document);
/// The same text for every way to name the same document. Empty when it is not there.
[[nodiscard]] QString WholeAddress(const QString& document);

} // namespace spark3d::ui::desktop
