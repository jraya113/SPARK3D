#pragma once

#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/kernel/weld_beads.hpp"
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

/// Smaller elements around a place, which grow away from it.
struct FinePlace {
    kernel::Vec3 at;
    double size = 1.0; // mm
};

/// A body of the study that is a weld.
struct WeldedJoint {
    std::string bodyId;
    std::vector<std::string> joined;           // The bodies that it holds together. They act on each other through it only
    std::vector<kernel::WeldSection> sections; // Empty when only its force is wanted
};

/// Everything a run needs, copied out of the document, so that it can go on in another thread.
struct RunRequest {
    Study study;
    kernel::Shape shape;
    std::map<std::string, int> faceIndices;  // By FaceKey, in the body that the face belongs to
    std::vector<kernel::Shape> others;       // The shapes of Study::others
    std::vector<std::string> names;          // Of the bodies, for messages, in the order of BodiesOf. Empty uses their IDs
    std::vector<WeldedJoint> welds;          // Of the bodies of the study
    std::vector<FinePlace> finer;            // On top of the sizes of the study
    std::filesystem::path solver;            // Empty looks beside the application and on PATH
    std::function<void(RunStage)> onStage;   // Called from the thread of the run
    std::function<void(int done, int most)> onIteration; // The same, in a flow study
    std::function<void(int microseconds)> onTime; // The same: how much of an impact is calculated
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
/// The part of RunStudy for flow studies. It uses OpenFOAM.
[[nodiscard]] kernel::Result<StudyResult> RunFlow(const RunRequest& request);
/// The part of RunStudy for cooling studies. It needs no other program.
[[nodiscard]] kernel::Result<StudyResult> RunCooling(const RunRequest& request);

} // namespace spark3d::simulation
