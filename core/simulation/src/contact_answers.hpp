#pragma once

#include "spark3d/simulation/deck.hpp"

namespace spark3d::simulation {

/// How hard parts that are touching press on each other, and what tries to move them sideways. The forces of
/// the contacts must be known.
void AddContactAnswers(StudyResult& result, const Deck& deck);
/// How hard the shanks of tightened bolts pull when all loads are on.
void AddBoltForces(StudyResult& result, const Deck& deck);

} // namespace spark3d::simulation
