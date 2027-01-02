#pragma once

#include "shared_value.hpp"

#include "spark3d/document/document_state.hpp"
#include "spark3d/sheetmetal/sheetmetal_types.hpp"

#include <memory>
#include <set>
#include <string>
#include <vector>

namespace spark3d::document {

struct MoldedState; // See molded_features.hpp

/// One body of the model as it is now. Only for the sources of this module.
struct BodyRecord {
    std::string id;
    std::string name;
    kernel::Shape shape;
    Shared<std::vector<FaceRef>> faces;
    Shared<std::vector<EdgeRef>> edges;
    Shared<std::set<std::string>> usedIds; // Every ID ever given out, so a lost one is never reused
    std::shared_ptr<const kernel::ShapeImpl> valid; // The last shape that is known to be valid
    sheetmetal::OpenBendsPtr openBends; // The bends of a sheet that lie flat, see SheetMetalUnfold

    std::shared_ptr<const MoldedState> molded; // What a MoldedPart made it from

    /// The size of a shape. Panels and drags ask for it again and again.
    struct Measured {
        std::shared_ptr<const kernel::ShapeImpl> of;
        double volume = 0.0;
        kernel::BoundingBox bounds{};
    };
    mutable Measured measured;

    /// What the file says about a body that was read from it. Reading rounds the last digit of some
    /// directions, so writing the shape or its signatures anew would change the file without a reason.
    struct Stored {
        std::shared_ptr<const kernel::ShapeImpl> of;
        std::string brep;
        double volume = 0.0;
        std::string signatures; // Those of its faces and edges, as JSON
    };
    std::shared_ptr<const Stored> stored;
};

/// The bodies of a document and the features that made them. Shapes never change once they are made,
/// so another thread can save these while the document is edited.
struct FinishedBodies {
    std::vector<FeatureNode> features;
    std::vector<BodyRecord> bodies;
    /// They only show the model to other programs and cannot stand in for a rebuild: in an assembly, whose parts have
    /// files of their own that may have changed, while a sheet lies flat, and in a molded part, because what these need
    /// is not in the shape. Of an assembly, only the bodies are here that its own features made or changed.
    bool displayOnly = false;
    std::vector<std::string> removed{}; // Bodies of placed or imported parts that later features used up
};

/// The bodies to save with these features. Null when an assembly only places parts.
[[nodiscard]] std::shared_ptr<const FinishedBodies> BodiesToKeep(const std::vector<FeatureNode>& features, const std::vector<BodyRecord>& bodies);

/// True when both lists make the same model.
[[nodiscard]] bool SameFeatures(const std::vector<FeatureNode>& a, const std::vector<FeatureNode>& b);

} // namespace spark3d::document
