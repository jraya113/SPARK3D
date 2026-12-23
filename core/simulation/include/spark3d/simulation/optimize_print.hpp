#pragma once

#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/simulation/results.hpp"
#include "spark3d/simulation/run_study.hpp"

#include <functional>
#include <vector>

namespace spark3d::simulation {

/// How to print a part so that it holds more with less plastic. Needs a stress study.

struct ReinforceOptions {
    double safety = 2.0;  // That the plastic should have
    double densest = 0.7; // Infill, from 0 to 1. Slicers need another pattern close to 1.
    bool thickerWalls = true; // Also adds lines to the walls, where that helps more than infill
    int mostRounds = 4;       // After the first
    std::function<void(int round, int most)> onRound; // Called from the thread of the run
};
struct Reinforced {
    StudyResult result;      // Its study has the denser regions and the thicker walls
    double massBefore = 0.0; // kg, with the same infill everywhere
    double safetyBefore = 0.0;
    double safetyAfter = 0.0;
};

/// The safety of the walls and the infill, without the most loaded 0.5 % of the places. At the edge
/// of a support, the calculated stress has no limit.
[[nodiscard]] double PrintSafety(const StudyResult& result);

/// Solves the study, makes the infill denser where that stiffens the part most, or the walls
/// thicker, whichever helps more for its weight, and does it again until the part is safe or
/// nothing helps any more. Fails like RunStudy.
[[nodiscard]] kernel::Result<Reinforced> ReinforceInfill(const RunRequest& request, const ReinforceOptions& options);

/// A way to put a part on the print bed.
struct PrintDirection {
    kernel::Vec3 up;
    double layerUse = 0.0; // Of the strength between the layers, where the load is highest
    double height = 0.0;   // mm, of the printed part
    double onBed = 0.0;    // mm2, of the flat faces that lie on the bed
};

/// All directions in which a flat face lies on the bed, the strongest first. This takes the stress
/// from the results as it is, so it is an estimate until the study is solved again.
[[nodiscard]] std::vector<PrintDirection> RankDirections(const StudyResult& result, const kernel::Shape& shape);

} // namespace spark3d::simulation
