#pragma once

#include "feature_operations.hpp"
#include "spark3d/kernel/molded_part.hpp"

namespace spark3d::document {

/// What a molded part is made of so far. It goes along with its body, so that every further element
/// can make the whole part anew.
struct MoldedState {
    kernel::MoldedPart part;
    kernel::Shape made; // The body as the last element left it
};

/// A molded part and its elements.
[[nodiscard]] kernel::Result<FeatureOutcome> EvaluateMolded(const FeatureNode& feature, const FeatureContext& context);

/// Where a new element belongs: behind the last element of its body, and in front of the features that
/// finish it, such as fillets. The end when nothing follows. Its sketch may have to go there first.
struct MoldedPlace {
    std::size_t index = 0;
    std::vector<std::size_t> sketches; // To move in front of it, in this order
    std::string error;
};
[[nodiscard]] MoldedPlace PlaceOfElement(const std::vector<FeatureNode>& features, const FeatureNode& element);

} // namespace spark3d::document
