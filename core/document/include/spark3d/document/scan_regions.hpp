#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/kernel/mesh_shape.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::document {

/// The record that holds the regions of the scans in the document.
inline constexpr std::string_view kScanRegionsRecord = "scanRegions";

/// How the user divided the mesh of a scan. Only the triangles are kept. The shapes of the regions follow from
/// where the triangles are, so they stay right when the body is moved or scaled.
struct ScanRegions {
    std::string bodyId;
    std::uint64_t mark = 0;   // Of the mesh it belongs to, see MarkOf
    std::vector<int> of;      // By triangle, from 0
    std::vector<int> kinds;   // By region, as scan::RegionKind counts them
};

/// Tells one mesh from another by how its triangles are connected, wherever it is.
[[nodiscard]] std::uint64_t MarkOf(const kernel::Triangles& mesh);

[[nodiscard]] std::vector<ScanRegions> ReadScanRegions(const ICommandSession& session);
/// The regions of a body, or ones without triangles when there are none or the mesh has changed since.
[[nodiscard]] ScanRegions RegionsOf(const ICommandSession& session, const std::string& bodyId, const kernel::Triangles& mesh);
/// Takes the place of the regions that this body had. Those of deleted bodies go away.
CommandResult StoreScanRegions(ICommandSession& session, const ScanRegions& regions);

} // namespace spark3d::document
