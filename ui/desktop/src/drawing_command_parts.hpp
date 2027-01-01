#pragma once

// What the files with the commands of a drawing share.

#include "spark3d/drawing/dimensions.hpp"

namespace spark3d::ui::desktop::detail {

using drawing::Sheet;
using drawing::View;

/// The middle of a view, for ChangeInPlace.
[[nodiscard]] inline drawing::CenterOf Centers(const drawing::Model& model) {
    return [&model](const Sheet& sheet, const View& view) { return model.Geometry(sheet, view)->Center(); };
}

} // namespace spark3d::ui::desktop::detail
