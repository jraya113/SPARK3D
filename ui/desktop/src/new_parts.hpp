#pragma once

#include "plugin_work.hpp"
#include "spark3d/document/length_unit.hpp"

#include <QString>
#include <QStringList>

#include <string>

namespace spark3d::ui::desktop {

/// The files of parts that were just saved, or why that did not work.
struct NewParts {
    QStringList files;
    std::string error;
};

/// Saves the parts of a builder into the file of the assembly, with the unit of that assembly. When one cannot be saved,
/// those before it are gone again.
[[nodiscard]] NewParts SaveParts(const BuilderWork& work, const QString& assembly, document::LengthUnit unit);
/// Takes parts out again that nothing uses yet.
void RemoveParts(const QStringList& files);

} // namespace spark3d::ui::desktop
