#pragma once

#include "spark3d/document/document_file.hpp"

#include <QString>

namespace spark3d::ui::desktop {

inline constexpr const char* kAssembly = document::kAssemblyProperty;

/// Why no new part or assembly with this name can be saved in the folder, or nothing.
[[nodiscard]] QString ProblemOfName(const QString& name, const QString& folder);

} // namespace spark3d::ui::desktop
