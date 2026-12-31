#pragma once

#include "spark3d/simulation/run_study.hpp"

#include <cstddef>
#include <functional>
#include <string>
#include <vector>

// Solving again with smaller elements where the stress is highest, until its peak stays the same.
namespace spark3d::simulation {

struct RefineRound {
    double size = 0.0; // mm, of the elements at the peak
    std::size_t elements = 0;
    double stress = 0.0; // MPa, the highest von Mises stress
    kernel::Vec3 at;
};

enum class RefineEnd {
    Settled,     // Smaller elements hardly change the stress any more
    SharpCorner, // It grows with each round, as at an inner corner without a fillet
    NotYet,      // It still changed when the rounds were over
};

struct RefineResult {
    StudyResult result; // Of the last round
    std::vector<RefineRound> rounds;
    RefineEnd end = RefineEnd::NotYet;
};

struct RefineOptions {
    double settled = 0.05; // The largest change from one round to the next
    int mostRounds = 5;
    std::function<void(const RefineRound&)> onRound; // Called from the thread of the run, after each one
};

/// False for studies without a stress in steady state.
[[nodiscard]] bool CanRefine(StudyKind kind);
/// How the stresses of the rounds end, the first round first.
[[nodiscard]] RefineEnd JudgeRounds(const std::vector<double>& stresses, double settled);
/// Takes as long as all of its rounds together. A cancelled run fails with an empty error.
[[nodiscard]] kernel::Result<RefineResult> RefineStudy(const RunRequest& request, const RefineOptions& options = {});
/// What the rounds say, in a sentence or two for the user.
[[nodiscard]] std::string InWords(const RefineResult& refined);

} // namespace spark3d::simulation
