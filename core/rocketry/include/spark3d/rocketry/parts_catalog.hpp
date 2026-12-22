#pragma once

#include "spark3d/rocketry/rocket_design.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace spark3d::rocketry {

enum class CatalogKind { Nose, Tube, Transition, Lug, Parachute };

/// A part that a maker sells. SI units, like the rest of `rocketry`.
struct CatalogPart {
    CatalogKind kind = CatalogKind::Tube;
    std::string maker;
    std::string number;
    std::string description;
    NoseShape shape = NoseShape::Conical;
    double length = 0.0;
    double foreDiameter = 0.0; ///< Of a parachute: when open. 0 for a nose.
    double aftDiameter = 0.0;
    double wallThickness = 0.0; ///< 0 for a solid part.
    double foreShoulderLength = 0.0;
    double aftShoulderLength = 0.0;
    double foreShoulderDiameter = 0.0;
    double aftShoulderDiameter = 0.0;
    double density = 0.0;
    double mass = 0.0;            ///< 0 when the maker names none.
    double dragCoefficient = 0.0; ///< Of a parachute, 0 when unknown.
};

struct PartsCatalog {
    std::vector<CatalogPart> parts;
    std::vector<std::string> problems; ///< With the number of the line.
};

/// Reads the table that scripts/make_rocket_data.py writes.
[[nodiscard]] PartsCatalog ReadPartsCatalog(std::string_view csv);

} // namespace spark3d::rocketry
