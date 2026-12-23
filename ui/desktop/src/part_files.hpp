#pragma once

#include <QString>

namespace spark3d::ui::desktop {

/// A property of a document that was started as an assembly, with the value "1".
inline constexpr const char* kAssembly = "assembly";

/// Why no new part or assembly with this name can be saved in the folder, or nothing.
[[nodiscard]] QString ProblemOfName(const QString& name, const QString& folder);

} // namespace spark3d::ui::desktop
