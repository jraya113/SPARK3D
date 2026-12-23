#pragma once

#include "spark3d/simulation/print_mesh.hpp"
#include "spark3d/simulation/results.hpp"

namespace spark3d::simulation {

/// Finds how the plastic of a printed part is loaded at every node, from the displacements. For
/// stress studies. Others stay as they are.
void FindPrintedStress(StudyResult& result, const PrintMesh& print);

} // namespace spark3d::simulation
