#pragma once

#include "spark3d/document/document_types.hpp"

#include <nlohmann/json_fwd.hpp>

#include <vector>

// Size and position of the faces and edges in a file. They tell which one a name belongs to when a newer version of
// Open CASCADE, or another program, counts the faces of a shape in another order.
namespace spark3d::document {

/// Of a face: `surf`, `area`, `centroid` and `normal`. Of an edge: `curve`, `length`, `midpoint` and `direction`.
/// Null when the numbers are not finite.
[[nodiscard]] nlohmann::json SignatureOf(const kernel::FaceInfo& face);
[[nodiscard]] nlohmann::json SignatureOf(const kernel::EdgeInfo& edge);

/// Finds for each item of the list the face or edge that it belongs to: the one at its `mapIndex` when its `sig` fits,
/// otherwise the only free one that it fits. Empty when that is not possible for every item.
[[nodiscard]] std::vector<std::size_t> MatchSignatures(const nlohmann::json& items, const std::vector<FaceRef>& faces);
[[nodiscard]] std::vector<std::size_t> MatchSignatures(const nlohmann::json& items, const std::vector<EdgeRef>& edges);

} // namespace spark3d::document
