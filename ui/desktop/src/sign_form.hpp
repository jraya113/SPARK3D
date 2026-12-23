#pragma once

#include "spark3d/drawing/drawing.hpp"

#include <QString>

#include <functional>

namespace spark3d::ui::desktop {

class ParameterDialog;

/// The inputs for a datum, a surface texture, a geometric tolerance or a weld symbol. Drawings and the
/// model use the same ones.
struct SignForm {
    std::function<drawing::Sign()> read;
    std::function<QString()> check; // What is missing, or an empty text
    std::function<void()> show;     // Shows only the inputs that fit the others. Call it after each change
};

/// The name of what a sign is.
[[nodiscard]] QString SignTitle(const drawing::Sign& sign);
/// The name of what a tolerance limits.
[[nodiscard]] QString CharacteristicTitle(drawing::Characteristic what, drawing::DimensionStandard standard);
/// Adds the inputs to a panel, which must outlive the form.
[[nodiscard]] SignForm AddSignFields(ParameterDialog& panel, const drawing::Sign& sign, drawing::DimensionStandard standard);

} // namespace spark3d::ui::desktop
