#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/mbd/annotations.hpp"

#include <string>
#include <vector>

// The annotations that the files of placed parts have, seen from the assembly.
namespace spark3d::document {
struct ComponentPart;
} // namespace spark3d::document

namespace spark3d::mbd {

/// The annotations of a file, on the faces and edges that its part has as this body of the assembly. Those on faces that the
/// assembly has changed, for example with a hole, are left out. They keep their places beside the part.
[[nodiscard]] AnnotationSet OnBody(AnnotationSet set, const document::ComponentPart& file, const document::ICommandSession& session, const std::string& body);

struct PartAnnotations {
    std::string body;
    AnnotationSet set;
};
/// Of every body that is a placed part with annotations, in the order of the bodies. Without hidden ones, and without files
/// that hide theirs, unless `withHidden`: a file for others has all, as that of one part has.
[[nodiscard]] std::vector<PartAnnotations> ComponentAnnotations(const document::ICommandSession& session, bool withHidden = false);

/// What to draw for them. None of them can be picked, because they belong to other files.
[[nodiscard]] std::vector<drawing::ModelAnnotation> ShownOnParts(const document::ICommandSession& session, const PartFeatures& part);

} // namespace spark3d::mbd
