#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/kernel/solid_from_surfaces.hpp"
#include "spark3d/scan/cover.hpp"

#include <atomic>
#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::document {

/// Which surface follows each triangle of a scan, and what else a solid along
/// the scan needs. The first surfaces are bodies of the document. The step of
/// the solid keeps all of it as text, so that nothing has to be fitted again.
struct ScanCover {
  scan::Covering covering;
  std::size_t bodies = 0; // How many of the surfaces are bodies
  double limit = 0.0;     // How far the scan may be from the surfaces, in mm
  double tolerance = 0.0; // Points farther away than this belong to a surface
                          // that has changed since.
  bool isRough = false; // The points of the mesh have the errors of a scanner.
};

[[nodiscard]] std::string TextOf(const ScanCover &cover,
                                 const kernel::Triangles &scan);
/// Nothing when the text is something else, or the mesh has changed since.
[[nodiscard]] std::optional<ScanCover>
ScanCoverOf(std::string_view text, const kernel::Triangles &scan);
/// Whether a ScanSolid step follows the scan instead of joining its surfaces.
[[nodiscard]] bool IsScanCover(std::string_view text);

struct CoveredScan {
  ScanCover cover;
  std::vector<std::string> usedBodyIds; // In the order of the first surfaces
};
/// Finds out where the scan has the given surfaces, and fits others to the rest
/// of it.
[[nodiscard]] kernel::Result<CoveredScan>
CoverScan(const ICommandSession &session, const std::string &scanBodyId,
          const std::vector<std::string> &surfaceBodyIds,
          const std::function<bool(double)> &progress);

struct SolidAlongScan {
  kernel::Joined solid;
  std::size_t facets =
      0; // Flat faces of single triangles, where no surface follows the scan
  std::vector<int>
      of{}; // By triangle: the surface that it got in the solid, or -1
};
/// The solid that follows a scan. `surfaces` are the bodies as they are now,
/// and `names` their ids.
[[nodiscard]] kernel::Result<SolidAlongScan>
MakeSolidAlongScan(const kernel::Triangles &scan, const ScanCover &cover,
                   const std::vector<kernel::Shape> &surfaces,
                   const std::vector<std::string> &names,
                   const std::atomic<bool> *stop = nullptr);

} // namespace spark3d::document
