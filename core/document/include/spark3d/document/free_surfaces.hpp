#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/scan/freeform.hpp"

#include <atomic>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::document {

/// Which triangles of a scan a FreeSurface step covers, as text for the document. It also tells whether the mesh is still
/// the same one.
[[nodiscard]] std::string TextOfTriangles(const kernel::Triangles& scan, std::vector<int> triangles);
/// Nothing when the mesh has changed since.
[[nodiscard]] std::vector<int> TrianglesOfText(const kernel::Triangles& scan, std::string_view text);

struct FittedFree {
    scan::Freeform surface; // Without its numbers when it comes from the cache of a document
    kernel::Shape shape;
};

/// The freeform surface for triangles of a scan. The last results are kept, because every change of a document asks again.
[[nodiscard]] kernel::Result<FittedFree> FitFreeSurface(const kernel::Shape& scan, std::string_view triangles, const std::vector<kernel::Shape>& neighbors,
                                                        const scan::FreeformOptions& options);

struct FreeSurfaceRequest {
    std::string scanBodyId;                  // A mesh
    std::vector<std::vector<int>> pieces;    // Triangles. A part that turns over is divided first, see ScanMesh::FreePieces
    std::vector<std::string> neighborBodyIds; // Surfaces that the new ones may run into
    scan::FreeformOptions options;
};

struct FreeSurfaces {
    struct Made {
        std::string bodyId;
        double within = 0.0, usual = 0.0, most = 0.0, joined = 0.0; // As in scan::Freeform
        bool keepsLimit = false;
    };
    std::vector<Made> made;
    int failed = 0;
    std::string problem; // Of the last one that failed
};

/// Adds a FreeSurface step for every piece. Each surface also runs into the ones made before it. On an error `session` may be
/// half changed, so work on a copy. `progress` gets the share that is done.
[[nodiscard]] kernel::Result<FreeSurfaces> MakeFreeSurfaces(ICommandSession& session, const FreeSurfaceRequest& request,
                                                            const std::atomic<bool>* stop = nullptr, const std::function<void(double)>& progress = {});

} // namespace spark3d::document
