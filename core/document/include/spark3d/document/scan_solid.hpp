#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/kernel/solid_from_surfaces.hpp"

#include <atomic>
#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::document {

/// The solid that surfaces enclose around a scan. The mesh says on which side of the surfaces the part is.
[[nodiscard]] kernel::Result<kernel::Joined> JoinAroundScan(const std::vector<kernel::Shape>& surfaces, const kernel::Triangles& scan,
                                                            const kernel::JoinSpec& spec, const std::atomic<bool>* stop = nullptr);

/// The solid of a ScanSolid step whose text is a ScanCover. The last ones are kept, because every change of a document asks again.
[[nodiscard]] kernel::Result<kernel::Joined> FollowScan(const std::vector<kernel::Shape>& surfaces, const std::vector<std::string>& names,
                                                        const kernel::Triangles& scan, const std::string& text, const std::atomic<bool>* stop = nullptr);

/// The closed spaces as text, for the step in a document.
[[nodiscard]] std::string TextOf(const kernel::KnownSpaces& spaces);
[[nodiscard]] kernel::KnownSpaces KnownSpacesOf(std::string_view text);

/// Where a scan has no surface.
struct OpenPlaces {
    std::vector<char> isOpen; // By triangle
    double share = 0.0;       // Of the area of the scan, from 0 to 1
};
/// A triangle is open when it is farther than `reach` from every surface.
[[nodiscard]] kernel::Result<OpenPlaces> FindOpenPlaces(const kernel::Triangles& scan, const std::vector<kernel::Shape>& surfaces,
                                                        double reach, const std::atomic<bool>* stop = nullptr);

struct ScanSolidRequest {
    std::string scanBodyId; // A mesh
    std::vector<std::string> surfaceBodyIds;
    double tolerance = 0.1; // How far the surfaces may be off, in mm
    bool roundings = true;  // Rounded edges become Fillet steps, whose radius can be changed
    bool fill = true;       // Where the surfaces leave the part open, the solid follows the scan
    std::vector<double> steps{1.0, 0.5, 0.25, 0.1}; // Radii that differ a little get one that is a multiple of these
};

struct ScanSolid {
    std::string bodyId;
    double volume = 0.0;
    double scanVolume = 0.0;
    double open = 0.0;                     // The share of the part, from 0 to 1, that the surfaces leave open
    std::vector<std::string> tooNarrow{};  // Bodies of surfaces that were left out, because the solid closes better so
    int freeLeft = 0;                      // Freeform surfaces that were left out for the same reason
    bool isFilled = false;                 // The solid follows the scan where it had no surface. It has no Fillet steps then
    std::size_t faces = 0, facets = 0;     // Of such a solid: all faces, and the flat ones of single triangles
    int surfacesLeft = 0;                  // Of such a solid: surfaces that no part of the scan follows
    int roundings = 0;                     // Rounded edges that were made
    int roundingsLeft = 0;                 // Those that could not be made. Their surfaces stay.
};

/// Adds the step that joins the surfaces, and one for each size of rounded edges. It tries how far the surfaces have to be
/// extended. When they leave a part open, it makes a solid that follows the scan there. On an error `session` may be half changed, so work on a copy.
[[nodiscard]] kernel::Result<ScanSolid> MakeScanSolid(ICommandSession& session, const ScanSolidRequest& request,
                                                      const std::atomic<bool>* stop = nullptr);

} // namespace spark3d::document
