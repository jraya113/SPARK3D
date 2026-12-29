#pragma once

#include <map>
#include <string>
#include <vector>

namespace spark3d::generators {

/// Pieces that are the same, to be sawn from bars of one section.
struct BarPiece {
    std::string section; // With its material: only pieces with the same text can share a bar
    double length = 0.0; // From tip to tip, in mm. A slanted end takes up all of it
    int quantity = 1;
    int item = 0; // Whatever the caller knows them by
};

struct BarStock {
    double length = 6000.0;                 // Of the bars that one can buy, in mm
    std::map<std::string, double> lengths{}; // Of the sections that come in another length
    double blade = 3.0;                     // How much each cut takes away
    double trim = 0.0;                      // Cut off at the first end of each bar, together with the blade

    [[nodiscard]] double LengthOf(const std::string& section) const;
};

/// Bars that are cut in the same way.
struct StockBar {
    std::string section;
    double length = 0.0;
    int count = 1;
    std::vector<BarPiece> pieces; // In the order in which they are cut, the longest first
    double left = 0.0;            // What remains of each bar, in mm
};

struct BarPlan {
    std::vector<StockBar> bars;    // By section, the fullest first
    std::vector<BarPiece> tooLong; // Longer than the bars of their section

    [[nodiscard]] int CountOf(const std::string& section) const;
};

/// Spreads the pieces over as few bars as it can find. It compares two ways: the longest piece first into
/// the first bar with room, and one bar after the other as full as possible. When both need the same number,
/// the one with the longer rest wins, because a long rest can be used again.
[[nodiscard]] BarPlan NestBars(const std::vector<BarPiece>& pieces, const BarStock& stock);

} // namespace spark3d::generators
