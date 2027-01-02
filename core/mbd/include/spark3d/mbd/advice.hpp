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

/// Something that could be written on the part, changed or taken away, and why.
struct Advice {
    enum class Kind { Add,
                      Change,
                      Remove };
    Annotation item; // As it would be. A new one has no ID yet
    std::string reason;
    Kind kind = Kind::Add;
    std::string before{}; // What a changed one says now
    bool byHand = false;  // A person wrote the one that it would change
};

/// Does what the advice says.
void Apply(AnnotationSet& set, const Advice& advice);

/// Suggests the datums that a part would rest on when it is measured, and geometric tolerances from them: the
/// place of holes by the screws that fit through, and the form of the main faces by their size. Datums that are
/// there already are used, and what has a tolerance gets no second one. In the order in which to add them.
[[nodiscard]] std::vector<Advice> SuggestTolerances(const AnnotationSet& set, const PartFeatures& part, const std::string& body,
                                                    const AdviceOptions& options);

} // namespace spark3d::mbd
