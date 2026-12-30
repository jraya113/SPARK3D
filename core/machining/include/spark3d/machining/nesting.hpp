#pragma once

#include "spark3d/kernel/flat_outline.hpp"

#include <atomic>
#include <cstddef>
#include <string>
#include <vector>

namespace spark3d::machining {

/// Something to cut out of sheets
struct FlatPart {
    std::string name;
    kernel::FlatOutline outline;
    int quantity = 1;
    bool canTurn = true; // By quarter turns. Not for material with a grain
};

/// A sheet with its corner at the zero point. In mm
struct Sheet {
    double width = 1000.0; // Along X
    double depth = 500.0;  // Along Y
    double thickness = 3.0;
    double margin = 10.0; // Stays free all around
    double gap = 5.0;     // Between the parts
    int most = 20;        // How many sheets there are
};

struct Placement {
    std::size_t part = 0;
    int sheet = 0;
    int quarters = 0; // Turned counter-clockwise by so many right angles first
    kernel::Vec2 shift{};
};

struct Nest {
    std::vector<Placement> placements;
    int sheets = 0;
    std::vector<int> missing; // For each part, how many found no place
    std::string problem;
};

/// Puts the parts close together, also into the holes of others. The largest ones come first.
[[nodiscard]] Nest NestParts(const std::vector<FlatPart>& parts, const Sheet& sheet, const std::atomic<bool>* cancel = nullptr);

[[nodiscard]] kernel::PathLoop Placed(const kernel::PathLoop& loop, const Placement& placement);
[[nodiscard]] kernel::FlatOutline Placed(const kernel::FlatOutline& outline, const Placement& placement);

struct Extent {
    kernel::Vec2 min{};
    kernel::Vec2 max{};
};
[[nodiscard]] Extent ExtentOf(const kernel::PathLoop& loop);

} // namespace spark3d::machining
