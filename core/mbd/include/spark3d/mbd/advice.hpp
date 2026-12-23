#pragma once

#include "spark3d/mbd/annotations.hpp"

#include <string>
#include <vector>

namespace spark3d::mbd {

struct AdviceOptions {
    enum class Accuracy { Fine, Medium, Coarse } accuracy = Accuracy::Medium;
    bool datums = true;
    bool holes = true; // Where the holes are
    bool faces = true; // How flat, square and round the others are
    Sight sight{};
};

/// A datum or a tolerance that the part could have, and why.
struct Advice {
    Annotation item; // Without an ID
    std::string reason;
};

/// Suggests the datums that a part would rest on when it is measured, and geometric tolerances from them: the
/// place of holes by the screws that fit through, and the form of the main faces by their size. Datums that are
/// there already are used, and what has a tolerance gets no second one. In the order in which to add them.
[[nodiscard]] std::vector<Advice> SuggestTolerances(const AnnotationSet& set, const PartFeatures& part, const std::string& body,
                                                    const AdviceOptions& options);

} // namespace spark3d::mbd
