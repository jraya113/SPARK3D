#pragma once

#include "spark3d/bim/ifc_document.hpp"

/// A conversion has parts that were there, parts that are torn down, and new ones.
namespace spark3d::bim {

enum class PhaseView {
    Everything,
    Before,     // As it was
    Demolition, // As it was, and what is torn down looks different
    After,      // When all is done
};

[[nodiscard]] bool IsSeen(BimPhase part, PhaseView view);
/// The building with the parts of that view only. Walls have no openings of doors and windows that aren't there.
[[nodiscard]] IfcDocument InPhase(const IfcDocument& building, PhaseView view);

} // namespace spark3d::bim
