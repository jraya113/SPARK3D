#pragma once

#include "spark3d/document/document_types.hpp"

#include <map>
#include <span>
#include <string>
#include <vector>

namespace spark3d::document {

/// Names for the copies of parts that patterns and mirrors made, by body ID: a copy of "Coupler:1" is "Coupler:2", or
/// the next number that no part has. `bodies` are the IDs of all bodies, in their order. Bodies that are no copies of
/// a part are left out.
[[nodiscard]] std::map<std::string, std::string> NamesOfCopies(std::span<const FeatureNode> features, const std::vector<std::string>& bodies);

} // namespace spark3d::document
