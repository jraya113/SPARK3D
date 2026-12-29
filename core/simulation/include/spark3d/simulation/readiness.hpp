#pragma once

#include "spark3d/simulation/study.hpp"

#include <functional>
#include <string>
#include <string_view>

namespace spark3d::simulation {

/// How far a study is, for the sign beside its name and for the Simulate button.
enum class StudyStatus {
    Incomplete, // Something is missing
    BrokenLink, // A body or a face that it uses no longer exists
    NeedsSolve, // Ready, but there are no results, or they are out of date
    Solving,
    Solved,
    Failed, // The last calculation of the study as it is now failed
};

/// The same for one support, load or local size.
enum class ItemStatus {
    Valid,
    Incomplete, // Needs a face, or has no size
    BrokenLink, // A face of it no longer exists
    Suppressed,
};

/// What a study cannot know about itself.
struct StudySurroundings {
    std::function<bool(std::string_view faceKey)> hasFace; // Of the document, by FaceKey. Empty takes all as there
    std::function<bool()> hasBodies;                       // All bodies of the study. Empty takes them as there
    bool solving = false;
    bool hasResult = false;
    bool outOfDate = false; // The result belongs to an earlier state of the study or of its bodies
    std::string failure;    // Why the last calculation of the study as it is now failed. Empty when it did not
};

struct Readiness {
    StudyStatus status = StudyStatus::Incomplete;
    std::string reason; // What the user has to do, or why it failed. Empty when there is nothing to say

    [[nodiscard]] bool CanSolve() const noexcept {
        return status == StudyStatus::NeedsSolve || status == StudyStatus::Solved || status == StudyStatus::Failed;
    }
};

[[nodiscard]] ItemStatus StatusOf(const Support& support, const StudySurroundings& around);
[[nodiscard]] ItemStatus StatusOf(const Load& load, const StudySurroundings& around);
[[nodiscard]] ItemStatus StatusOf(const LocalSize& size, const StudySurroundings& around);

[[nodiscard]] Readiness ReadinessOf(const Study& study, const StudySurroundings& around);

} // namespace spark3d::simulation
