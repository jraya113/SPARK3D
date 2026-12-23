#pragma once

#include "spark3d/meshing/volume_mesh.hpp"
#include "spark3d/simulation/run_study.hpp"

namespace spark3d::simulation {

/// Prints the body slice by slice in the calculation, then takes it off the bed. `mesh` is the body,
/// on which the results are shown. Reports its slices through `onIteration`.
[[nodiscard]] kernel::Result<StudyResult> RunWarping(const RunRequest& request, meshing::VolumeMesh mesh);

} // namespace spark3d::simulation
