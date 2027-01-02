#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/document/document_types.hpp"
#include "spark3d/kernel/kernel_types.hpp"

#include <atomic>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::recognition {

/// How far a rebuilt solid is from the original.
struct Comparison {
    double originalVolume = 0.0;
    double rebuiltVolume = 0.0;
    double originalArea = 0.0;
    double rebuiltArea = 0.0;
    /// The largest distance between the two surfaces, in mm, at points all over both.
    double largestGap = 0.0;
    /// How large it may be. Roundings along curved edges are freely formed, and never come out the same to the last digit.
    double gapAllowed = 0.001;

    /// True when nobody could tell the two apart.
    [[nodiscard]] bool Matches() const;
};

/// Compares two solids that lie at the same place.
[[nodiscard]] kernel::Result<Comparison> CompareSolids(const kernel::Shape& original, const kernel::Shape& rebuilt);

struct FeatureCounts {
    int extrusions = 0;
    int revolutions = 0;
    int pockets = 0; // Cuts of any outline
    int holes = 0;   // Single ones, also when one feature drills several
    int fillets = 0; // Features, each of which may round many edges
    int chamfers = 0;
    int shells = 0;
    int sweeps = 0; // Their bores count as pockets
    int lofts = 0;
    int coils = 0;    // Threads and the like
    int patterns = 0; // Also mirrors. What they repeat counts once

    [[nodiscard]] int Total() const { return extrusions + revolutions + pockets + holes + fillets + chamfers + shells + sweeps + lofts + coils; } // Without patterns
};

struct Recognition {
    /// Rebuild the solid in this order. They have IDs, and they all work on the same body.
    std::vector<document::FeatureNode> features;
    /// What the formulas of the features use. They have to be in the document first, see UseFeatures.
    std::vector<document::ParameterInput> parameters;
    FeatureCounts counts;
    /// True when the features alone make the solid. Otherwise the first one is an ImportedBody that
    /// holds the part of the shape that could not be explained.
    bool complete = false;
    Comparison comparison;
};

struct RecognitionOptions {
    std::string bodyId = "body_1";   // The body that the features make
    int firstFeatureNumber = 1;      // For "feat_<number>"
    double secondsAtMost = 40.0;     // After this, whatever has not been explained stays as it is
    const std::atomic<bool>* cancelled = nullptr; // Set it to true to stop. The search then fails
    /// For measured solids: sizes may change by this much, in mm, to become multiples of `roundTo`, the
    /// coarsest first, and equal shapes in equal steps become patterns. 0 keeps the solid exactly.
    double slack = 0.0;
    std::vector<std::string> takenNames{}; // Of the parameters that the document has already
    std::vector<double> roundTo{1.0, 0.5, 0.25, 0.1, 0.05, 0.01};
};

/// Finds holes, extrusions, turned bodies, lofts, bent pipes, shells, pockets, fillets and chamfers in a single solid. Fails when there are
/// none, or when the shape is no solid. The solid itself stays as it is.
[[nodiscard]] kernel::Result<Recognition> RecognizeFeatures(
    const kernel::Shape& solid, const RecognitionOptions& options = {});

/// The feature that brought a body into the document from a file, or empty.
[[nodiscard]] std::string ImportOf(const document::ICommandSession& session, std::string_view bodyId);

/// Runs RecognizeFeatures on an imported body as it was read, without changing the document.
[[nodiscard]] kernel::Result<Recognition> RecognizeImport(
    const document::ICommandSession& session, std::string_view importFeatureId,
    const std::atomic<bool>* cancelled = nullptr);

/// Puts the features and their parameters in the place of an imported body, as one undo step.
[[nodiscard]] document::CommandResult UseFeatures(document::ICommandSession& session, const std::string& importFeatureId,
                                                  const Recognition& recognition);

} // namespace spark3d::recognition
