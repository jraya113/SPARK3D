#pragma once

#include "spark3d/document/length_unit.hpp"

#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

// Finds parameters that are counts by the units of the formulas they are in: the second one in "width / count".
namespace spark3d::document {

using Kinds = std::map<std::string, ValueKind>;

/// A formula, and what it gives.
using KnownFormula = std::pair<std::string, ValueKind>;

/// Changes parameters in `kinds` from a length to a number where the formulas fit better then. When it could be one
/// parameter or another, as in "a * b", both stay lengths.
/// `sizes` are the formulas of the model, `expressions` those of the parameters, by name, and `settled` holds the
/// parameters that nothing changes any more.
void FindCounts(Kinds& kinds, const std::vector<KnownFormula>& sizes, const std::map<std::string, std::string>& expressions,
                const std::set<std::string>& settled);

} // namespace spark3d::document
