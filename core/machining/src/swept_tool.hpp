#pragma once

#include "spark3d/machining/cut_grid.hpp"
#include "spark3d/machining/program_reader.hpp"

#include <vector>

namespace spark3d::machining {

/// A straight part of a move, for the simulator
struct Piece {
    const Motion* motion = nullptr;
    const Tool* tool = nullptr;
    kernel::Vec3 from{};
    double alongX = 1.0; // Direction seen from above
    double alongY = 0.0;
    double length = 0.0; // Seen from above
    double slope = 0.0;  // How much it rises for each mm of that length
    double lowest = 0.0; // Of the tip

    [[nodiscard]] kernel::Vec3 At(double along) const noexcept {
        return {from.x + alongX * along, from.y + alongY * along, from.z + slope * along};
    }
};

/// Divides arcs so finely that no part of them is more than 0.002 mm away
void AddPieces(const Motion& motion, const Tool& tool, std::vector<Piece>& pieces);

/// A round body around the axis of the tool: its end is flat, with a round corner
struct Swept {
    double radius = 0.0;
    double corner = 0.0;
    double above = 0.0; // How far its end is above the tip of the tool
};

/// How low the body gets over this place on its way. kNoHeight's opposite, infinity, when it does not pass over it.
[[nodiscard]] double LowestOver(const Piece& piece, const Swept& body, double x, double y) noexcept;

struct Columns {
    int first = 0;
    int end = 0;
};

/// The places of a row that the body can pass over, or a few more
[[nodiscard]] Columns ColumnsUnder(const Piece& piece, double radius, const Grid& grid, int row) noexcept;

/// The rows that the body can pass over
[[nodiscard]] Columns RowsUnder(const Piece& piece, double radius, const Grid& grid) noexcept;

} // namespace spark3d::machining
