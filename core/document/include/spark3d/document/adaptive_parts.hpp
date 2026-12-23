#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/kernel/kernel_types.hpp"

#include <string>
#include <string_view>
#include <vector>

// Parts whose size follows the assembly around them: a parameter of the part takes a distance or a diameter that
// is measured there. The part file changes, as in Inventor. Zero Qt dependencies.
namespace spark3d::document {

inline constexpr std::string_view kAdaptiveRecord = "adaptive";

/// The numbers are stored in saved documents, so append and never reorder.
enum class AdaptiveMeasure { Distance,   // Between two faces, edges or work features
                             Diameter }; // Of a round face or edge

struct AdaptiveSize {
    std::string componentId; // The feature that places the part
    std::string parameter;   // In the file of the part
    AdaptiveMeasure measure = AdaptiveMeasure::Distance;
    std::string firstItem; // On other parts, as a constraint has them
    std::string secondItem{}; // Of a distance
    double added = 0.0;       // Such as a play. Can be below 0

    bool operator==(const AdaptiveSize&) const = default;
};

[[nodiscard]] std::vector<AdaptiveSize> ReadAdaptiveSizes(const ICommandSession& session);
/// Fails when a new one cannot be measured, or when its parameter is not one that it can change.
CommandResult WriteAdaptiveSizes(ICommandSession& session, const std::vector<AdaptiveSize>& all);

/// What the parameter has to be now, in mm.
[[nodiscard]] kernel::Result<double> MeasureFor(const ICommandSession& session, const AdaptiveSize& size);

/// A part file that does not fit any more.
struct AdaptiveChange {
    std::string file; // As in FeatureNode::componentFile
    std::vector<ParameterInput> parameters;
};
/// Sizes whose places are gone are left out.
[[nodiscard]] std::vector<AdaptiveChange> ChangesToAdapt(const ICommandSession& session);
/// Changes the parameters in the file. Nothing is written when the part cannot be built with them.
[[nodiscard]] kernel::Result<bool> AdaptFile(const AdaptiveChange& change, ComponentLibrary& library);

} // namespace spark3d::document
