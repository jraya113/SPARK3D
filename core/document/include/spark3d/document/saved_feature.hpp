#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/document/document_state.hpp"
#include "spark3d/document/parameter_notes.hpp"
#include "spark3d/kernel/kernel_types.hpp"

#include <memory>
#include <string>
#include <string_view>
#include <vector>

// Features that are kept in a file and used again in other parts, such as a keyway or a mounting boss, with the
// sizes that it asks for each time. The file is an ordinary document with a record that says which of its
// features are meant. Zero Qt dependencies.
namespace spark3d::document {

inline constexpr std::string_view kSavedFeatureRecord = "savedFeature";

struct SavedFeature {
    std::string name;
    std::vector<std::string> featureIds; // In the order of the history. The first one is a sketch
    std::vector<std::string> asked;      // Parameters that whoever uses it can change

    bool operator==(const SavedFeature&) const = default;
};

/// Without features when the document is no saved feature.
[[nodiscard]] SavedFeature ReadSavedFeature(const DocumentState& state);

/// These features with the sketches and work features that they need, in the order of the history. Fails when
/// they cannot stand on their own, for example because no sketch says where they are.
[[nodiscard]] kernel::Result<std::vector<std::string>> FeaturesToSave(const ICommandSession& session, const std::vector<std::string>& chosen);

/// The parameters that these features use, and those that these are made of.
[[nodiscard]] std::vector<std::string> ParametersOf(const ICommandSession& session, const std::vector<std::string>& featureIds);

/// A size without a formula that gets a name, so that it can be asked for.
struct NamedSize {
    ModelValue size;
    std::string name;
};

/// The document to save. It has the whole part, so that the feature can still be changed in it, but nothing
/// that says whose part it is.
[[nodiscard]] kernel::Result<DocumentState> SaveFeature(const ICommandSession& session, const SavedFeature& saved,
                                                        const std::vector<NamedSize>& sizes);

/// A saved feature that is ready to use. It can be used many times.
struct OpenedFeature {
    SavedFeature saved;
    std::shared_ptr<ICommandSession> part; // The document in the file
    bool changesABody = false;             // It needs one to work on, such as a pocket
};
[[nodiscard]] kernel::Result<OpenedFeature> OpenSavedFeature(const DocumentState& file);

/// Where a saved feature goes.
struct FeatureTarget {
    std::string bodyId;  // The body that it changes. Empty when it makes its own
    std::string faceId;  // The flat face of that body that it sits on, or
    std::string planeId; // a work plane, or one of the origin such as "origin/xz"
    kernel::Vec3 at{};   // The middle of its first sketch goes here, or right above or below
    double angleDegrees = 0.0;
};

/// Puts the feature into the part, as one undo step. `values` are formulas for the parameters that it asks for.
/// Parameters whose names are taken get other names. The features go into a folder of the browser.
CommandResult PlaceSavedFeature(ICommandSession& session, const OpenedFeature& feature, const FeatureTarget& target,
                                const std::vector<ParameterInput>& values);

/// The bodies that PlaceSavedFeature would change or make.
[[nodiscard]] kernel::Result<FeaturePreview> PreviewSavedFeature(const ICommandSession& session, const OpenedFeature& feature,
                                                                 const FeatureTarget& target, const std::vector<ParameterInput>& values);

} // namespace spark3d::document
