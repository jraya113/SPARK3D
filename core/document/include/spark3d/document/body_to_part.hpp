#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/document/document_state.hpp"
#include "spark3d/kernel/kernel_types.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace spark3d::document {

/// A body of a document as a document of its own, to be saved and placed in its place.
struct BodyAsPart {
    DocumentState part;
    /// The features that made the body and that the part has now. Nothing else needs them. Empty when
    /// something does: the part has the finished body then, without its features.
    std::vector<std::string> movedFeatureIds;
};

/// Does not change the session. See ICommandSession::PutComponentForBody for the next step.
[[nodiscard]] kernel::Result<BodyAsPart> PartFromBody(const ICommandSession& session, std::string_view bodyId);

} // namespace spark3d::document
