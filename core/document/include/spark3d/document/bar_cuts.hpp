#pragma once

#include "spark3d/document/cut_list.hpp"
#include "spark3d/generators/bar_nesting.hpp"

#include <string>
#include <vector>

namespace spark3d::document {

/// What the saw cuts from bars and pipes that come in a fixed length. `item` is the index of the row.
/// A bent part takes the length along its middle.
[[nodiscard]] std::vector<generators::BarPiece> BarPiecesOf(const std::vector<CutListRow>& rows);

/// Which pieces come from which bar, as a table for a spreadsheet. `rows` are those that the pieces were made from.
[[nodiscard]] std::string BarPlanCsv(const generators::BarPlan& plan, const std::vector<CutListRow>& rows);

} // namespace spark3d::document
