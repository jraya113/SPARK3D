#pragma once

#include "spark3d/document/command_session.hpp"

#include <string>
#include <vector>

namespace spark3d::document {

/// Parts of a frame that are the same: cut from the same section to the same length and angles.
struct CutListRow {
    std::string name;    // "SHS 40x40x3" or "Plate 40x40x5"
    double length = 0.0; // From tip to tip. 0 for plates
    double startAngle = 0.0; // How far the ends are off a square cut, the smaller one first
    double endAngle = 0.0;
    bool bent = false; // Then `length` is measured along the middle of the section
    double volume = 0.0; // Of one of them
    std::vector<std::string> bodyIds;
};

/// Every member, cap and gusset of the frames in the model as it is now, trimmed ends included.
/// Members come first, by section and then the longest first.
[[nodiscard]] std::vector<CutListRow> CutListOf(const ICommandSession& session);

/// The list as a table for a spreadsheet. Texts are in quotes, and numbers use a point.
[[nodiscard]] std::string CutListCsv(const std::vector<CutListRow>& rows, double densityKgM3);

} // namespace spark3d::document
