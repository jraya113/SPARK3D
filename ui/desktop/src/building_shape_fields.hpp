#pragma once

#include "spark3d/bim/ifc_document.hpp"

#include <functional>

namespace spark3d::ui::desktop {

class ParameterDialog;

/// The fields for a sloped roof, a stair, a ramp, a railing or a glass wall, and what gives the part their values.
/// Empty, and without fields, for all other parts.
[[nodiscard]] std::function<bim::Result<bool>(bim::IfcDocument&)> SpecialFields(ParameterDialog& panel, const bim::IfcDocument& building, const bim::IfcElement& part);

} // namespace spark3d::ui::desktop
