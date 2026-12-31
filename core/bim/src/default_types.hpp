#pragma once

#include "spark3d/bim/ifc_document.hpp"

#include <string>

namespace spark3d::bim {

/// The ID of the type for a new part of this material and these sizes, such as "Wall 200 mm, Brick". The type is added
/// to the building when it is not there yet.
std::string TypeFor(IfcDocument& building, IfcElementType part, const std::string& material, double widthM, double heightM, const SteelSection& section = {});

} // namespace spark3d::bim
