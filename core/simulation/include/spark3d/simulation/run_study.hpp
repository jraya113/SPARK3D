#pragma once

#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/simulation/results.hpp"
#include "spark3d/simulation/study.hpp"

#include <atomic>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace spark3d::simulation {

enum class RunStage { Meshing, Solving, Reading };

/// Everything a run needs, copied out of the document, so that it can go on in another thread.
struct RunRequest {
    Study study;
    kernel::Shape shape;
    std::map<std::string, int> faceIndices;  // By FaceKey, in the body that the face belongs to
    std::vector<kernel::Shape> others;       // The shapes of Study::others
    std::vector<std::string> names;          // Of the bodies, for messages, in the order of BodiesOf. Empty uses their IDs
    std::filesystem::path solver;            // Empty looks beside the application and on PATH
    std::function<void(RunStage)> onStage;   // Called from the thread of the run
    std::function<void(int done, int most)> onIteration; // The same, in a flow study
    std::function<void(int microseconds)> onTime; // The same: how much of an impact is calculated
    /// The lines that Gmsh and the solvers write. Called from the thread of the run. Those of Gmsh
    /// come when it is done with a body.
    std::function<void(const std::string& line)> onLog;
    std::atomic<bool>* cancel = nullptr;
    std::atomic<bool>* enough = nullptr;     // Ends an impact early, and keeps what was found until then
};

/// True when CalculiX is installed where SPARK3D looks for it.
[[nodiscard]] bool SolverIsInstalled();
/// The same for OpenFOAM, which flow studies need.
[[nodiscard]] bool FlowSolverIsInstalled();

/// The element size that a study with elementSize 0 uses, in mm.
[[nodiscard]] double AutomaticElementSize(const kernel::Shape& shape);

/// Divides the body into elements, solves the study with CalculiX and reads the results.
/// Takes seconds to minutes. A cancelled run fails with an empty error. Meshing cannot be
/// interrupted, so cancelling takes effect after it.
[[nodiscard]] kernel::Result<StudyResult> RunStudy(const RunRequest& request);
/// The input file for CalculiX that RunStudy would solve, for another program or for a look at it.
/// Not for flow, warping, impact and cooling studies, which have no such file.
[[nodiscard]] kernel::Result<std::string> WriteSolverInput(const RunRequest& request);
/// The part of RunStudy for flow studies. It uses OpenFOAM.
[[nodiscard]] kernel::Result<StudyResult> RunFlow(const RunRequest& request);
/// The part of RunStudy for cooling studies. It needs no other program.
[[nodiscard]] kernel::Result<StudyResult> RunCooling(const RunRequest& request);

} // namespace spark3d::simulation
