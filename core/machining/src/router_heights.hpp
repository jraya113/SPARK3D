#pragma once

#include "spark3d/machining/flat_cut.hpp"

#include <vector>

namespace spark3d::machining {

/// How a router goes down around a closed line: slanted to each level, once around there, and over the tabs in the end.
class RouterHeights {
public:
    RouterHeights(const kernel::PathLoop& loop, const FlatProcess& process, double thickness, bool isHole);

    struct Step {
        kernel::PathPiece piece;
        double z = 0.0; // At its end
    };
    [[nodiscard]] std::vector<Step> Steps() const;

private:
    [[nodiscard]] double HeightAt(double along) const; // All rounds after each other
    [[nodiscard]] double TabAt(double along) const;    // The least height because of the tabs
    void AddTabs(const FlatProcess& process, double thickness);

    const kernel::PathLoop& loop_;
    double length_ = 0.0;
    std::vector<double> levels_; // From above the sheet to the last one
    double slant_ = 0.0; // Length of the way down for each mm
    std::vector<double> starts_; // Along the way, where the tool begins to leave each level
    double total_ = 0.0;
    std::vector<double> tabs_; // Their middles
    double tabHalf_ = 0.0;
    double tabTop_ = 0.0;
};

} // namespace spark3d::machining
