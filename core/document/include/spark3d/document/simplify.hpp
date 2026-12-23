#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/document/document_types.hpp"

#include <set>
#include <string>
#include <vector>

namespace spark3d::document {

struct SimplifyOptions {
    bool withoutHiddenParts = true; // Those that nobody can see from outside
    double smallestPart = 0.0;      // Parts whose longest side is shorter go. In mm
    double largestHole = 0.0;       // Round holes and slots up to this size are filled. In mm
    bool withoutVoids = true;       // Fills closed spaces inside of the solids
    bool asOneBody = true;          // Otherwise every part stays a body of its own
};

/// The bodies that Simplify would leave out, among those in `bodies`.
/// `seen` comes from BodiesSeenFromOutside, and is only used with withoutHiddenParts.
[[nodiscard]] std::set<std::string> LeftOut(const ICommandSession& session, const std::vector<std::string>& bodies,
                                            const std::set<std::string>& seen, const SimplifyOptions& options);

[[nodiscard]] kernel::Result<std::set<std::string>> BodiesSeenFromOutside(const ICommandSession& session, const std::vector<std::string>& bodies);

struct SimplifiedModel {
    DocumentState part; // To be saved as a file of its own
    int bodies = 0;     // That it was made from
    int holes = 0;      // Filled
    int voids = 0;
    int faces = 0;
    int facesBefore = 0; // Of all the bodies, also of those that were left out
    std::string note;    // What could not be done, or empty
};

/// One light part from the bodies, without the details that `options` name. Does not change the session.
[[nodiscard]] kernel::Result<SimplifiedModel> Simplify(const ICommandSession& session, const std::vector<std::string>& bodies,
                                                       const std::set<std::string>& leftOut, const SimplifyOptions& options);

} // namespace spark3d::document
