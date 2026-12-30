#pragma once

#include "spark3d/machining/cut_grid.hpp"
#include "spark3d/machining/machine.hpp"
#include "spark3d/machining/program_reader.hpp"
#include "spark3d/machining/program_writer.hpp"

#include <atomic>
#include <cstddef>
#include <vector>

namespace spark3d::machining {

/// What a milling program meets on the machine, in the coordinates of the program
struct MillJob {
    Stock stock;             // Before the program
    std::vector<float> part; // How high the finished part is over each place of the grid. Empty without a part
    std::vector<Tool> tools; // With a single one, the program does not have to name it
    double lowest = 0.0;     // The tip must not go deeper than this, or it cuts the table
    double tolerance = 0.03; // How much deeper than the part the tool may cut, in mm
};

/// Cuts a virtual block with the moves of a program. After each part of the program the block can be looked at.
/// The height that a tool leaves over a place of the grid is exact, for tools that move along lines.
class MillSimulation {
public:
    explicit MillSimulation(MillJob job);

    /// Goes on to just before this move. Stops early when `cancel` becomes true; the block is of no use then.
    void AdvanceTo(const Program& program, std::size_t motion, const std::atomic<bool>* cancel = nullptr);

    [[nodiscard]] const Stock& Block() const noexcept { return job_.stock; }
    [[nodiscard]] std::size_t NextMotion() const noexcept { return next_; }
    /// What went wrong so far, in the order of the program. At most one of each kind for a line.
    [[nodiscard]] const std::vector<Issue>& Issues() const noexcept { return issues_; }

    /// How much material is still on the part where it is thickest, in mm. 0 without a part.
    [[nodiscard]] double MostLeft() const noexcept;

private:
    MillJob job_;
    std::size_t next_ = 0;
    std::vector<Issue> issues_;
};

struct MillReview {
    std::vector<Issue> issues;
    std::vector<int> files; // For each issue, the number of its program, from 0
    Stock stock;            // After all programs
    double seconds = 0.0;   // About how long the machine runs
    double mostLeft = 0.0;  // How much material stays on the part where it is thickest, in mm

    [[nodiscard]] bool IsBlocked() const noexcept;
};

/// Reads the finished programs one after another, as the machine does, and cuts the block with them.
[[nodiscard]] MillReview ReviewMillPrograms(const std::vector<ProgramFile>& files, const Machine& machine, const MillJob& job,
                                            const std::atomic<bool>* cancel = nullptr);

} // namespace spark3d::machining
