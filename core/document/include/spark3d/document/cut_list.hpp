#pragma once

#include "spark3d/document/command_session.hpp"

#include <string>
#include <vector>

namespace spark3d::document {

/// Parts that are the same: cut from the same section, pipe or wire to the same length and angles.
struct CutListRow {
    std::string name;    // "SHS 40x40x3", "Pipe DN 50" or "Wire 0.5 mm²"
    double length = 0.0; // From tip to tip. 0 for plates, elbows and flanges
    bool angles = false;     // The angles below are known. Pipes have no square end at a branch
    double startAngle = 0.0; // How far the ends are off a square cut, the smaller one first
    double endAngle = 0.0;
    bool bent = false; // Then `length` is measured along the middle of the section
    bool fromBar = false; // Sawn from a bar or pipe that comes in a fixed length, so not a plate, a fitting, a hose or a wire
    std::string bends;   // Of a tube: straight length, turn of the tube and angle, for each bend
    double volume = 0.0; // Of one of them. 0 for wires, whose weight is not known
    int quantity = 1;
    std::vector<std::string> bodyIds;
    std::string material; // Of its own, or empty for that of the document
    double density = 0.0; // In kg/m³. 0 for that of the document
};

/// Every member, cap and gusset of the frames in the model as it is now, trimmed ends included,
/// and the pipes, elbows, flanges and wires. Parts with a length come first, by section and then the longest first.
[[nodiscard]] std::vector<CutListRow> CutListOf(const ICommandSession& session);

/// Counts the row to the one of the same parts, or puts it at the end.
void AddToCutList(std::vector<CutListRow>& rows, CutListRow row);

/// The straight bars and tubes that no Frame or Pipe made, such as an extruded circle or a placed part. Something
/// counts as one when it has the same section almost all along, and is at least three times as long as wide.
[[nodiscard]] std::vector<CutListRow> OtherBars(const ICommandSession& session);

/// One wire of a Harness feature.
struct HarnessWireInfo {
    std::string harness; // ID of the feature
    std::string name;    // Of the feature
    int wire = 0;        // Its place in the harness, from 0
    double area = 0.0;   // Of the copper, mm^2
    double length = 0.0; // Slack included
    std::string label{}; // Such as "W1, J1.1 to J2.4". Empty when the wire has no name
};
/// The wires of all cable harnesses in the model as it is now.
[[nodiscard]] std::vector<HarnessWireInfo> HarnessWires(const ICommandSession& session);

/// The list as a table for a spreadsheet. Texts are in quotes, and numbers use a point.
/// `densityKgM3` is that of the document.
[[nodiscard]] std::string CutListCsv(const std::vector<CutListRow>& rows, double densityKgM3);

} // namespace spark3d::document
