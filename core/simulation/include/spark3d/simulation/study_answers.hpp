#pragma once

#include "spark3d/simulation/results.hpp"

#include <string>
#include <vector>

namespace spark3d::simulation {

/// Whether the part does its job.
enum class Verdict { Good, Bad, Unknown };

struct StudyAnswer {
    Verdict verdict = Verdict::Unknown;
    /// Whole sentences, the most important one first, such as "It holds, and could take 1.67× this load."
    std::vector<std::string> sentences;
};

/// What the results mean, in plain words.
[[nodiscard]] StudyAnswer InWords(const StudyResult& result);

} // namespace spark3d::simulation
