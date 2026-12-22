#pragma once

#include "spark3d/kernel/sketch_profile.hpp"

#include <QString>

#include <vector>

namespace spark3d::ui::desktop {

/// The outlines of the letters as closed loops of lines and splines. The base line starts at the
/// origin, and capital letters are `height` tall.
[[nodiscard]] std::vector<kernel::ProfileCurve> TextOutlines(const QString& text, const QString& family, double height);

} // namespace spark3d::ui::desktop
