#pragma once

#include "spark3d/bim/ifc_document.hpp"

#include <atomic>
#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

/// Checks whether a building says what a customer or an authority wants to know, from an IDS file (Information Delivery
/// Specification 1.0 of buildingSMART)
namespace spark3d::bim_engines {

struct RequirementFailure {
    std::string part;   // Its ID. Empty when the building as a whole does not fit.
    std::string reason; // Such as "Pset_WallCommon.FireRating is missing"
};

/// One specification of the file and how the building fits to it
struct RequirementResult {
    std::string name;
    std::string description;
    std::size_t checked = 0; // Parts that it is about
    std::vector<RequirementFailure> failures;
    /// Why SPARK3D cannot check it or a part of it. Empty when it can.
    std::string open;

    [[nodiscard]] bool IsMet() const { return failures.empty() && open.empty(); }
};

/// Ends early with an error when `stop` becomes true.
[[nodiscard]] bim::Result<std::vector<RequirementResult>> CheckRequirements(const bim::IfcDocument& building, const std::string& idsText,
                                                                            const std::atomic<bool>* stop = nullptr);
[[nodiscard]] bim::Result<std::vector<RequirementResult>> CheckRequirementsFile(const bim::IfcDocument& building, const std::filesystem::path& file,
                                                                                const std::atomic<bool>* stop = nullptr);

} // namespace spark3d::bim_engines
