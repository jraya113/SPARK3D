#pragma once

#include "spark3d/machining/machine.hpp"
#include "spark3d/machining/nesting.hpp"
#include "spark3d/machining/program_reader.hpp"
#include "spark3d/machining/program_writer.hpp"

#include <string>
#include <vector>

namespace spark3d::machining {

/// How to cut a sheet. Lengths in mm, feeds in mm/min
struct FlatProcess {
    double kerf = 0.2; // How wide the beam or the torch cuts. A router takes the diameter of its tool
    double feed = 1000.0;
    // Laser and plasma
    double leadIn = 2.0;  // From the hole that the beam makes at first to the outline
    double leadOut = 0.0; // Away from the outline at the end
    double pierceTime = 0.0; // In seconds
    double power = 1000.0;   // The number after S. Laser only
    bool evenPower = true;   // The laser gets weaker when the machine slows down (M4). GRBL only
    int passes = 1;          // Laser only
    double pierceHeight = 3.8; // Of the torch. Plasma only
    double cutHeight = 1.5;    // Plasma only
    // Router
    Tool tool;
    double stepdown = 1.5;
    double plunge = 300.0;
    double spindle = 18000.0;
    double below = 0.2; // How much deeper than the sheet the tool goes
    int tabs = 4;       // Small bridges that hold each part
    double tabWidth = 5.0;
    double tabHeight = 1.0;

    [[nodiscard]] double Width(MachineKind kind) const noexcept { return kind == MachineKind::Mill ? tool.diameter : kerf; }
};

[[nodiscard]] std::string ProblemOf(const FlatProcess& process, const Machine& machine, const Sheet& sheet);

/// The gap between the parts, or a wider one when the cut does not fit into it. Some material then stays between the
/// cuts of two parts.
[[nodiscard]] double GapFor(double gap, const FlatProcess& process, MachineKind kind) noexcept;

struct FlatPaths {
    std::vector<Motion> motions; // The top of the sheet is at height 0
    std::vector<std::string> notes;
    std::string problem;
};

/// The way of the tool around the parts of one sheet: what lies in a hole first, then the holes, then the outline.
[[nodiscard]] FlatPaths MakeFlatPaths(const std::vector<kernel::FlatOutline>& placed, const FlatProcess& process,
                                      const Machine& machine, const Sheet& sheet);

[[nodiscard]] ProgramFile WriteFlatProgram(const std::vector<Motion>& motions, const FlatProcess& process,
                                           const Machine& machine, const WriterOptions& options);

/// What a program for a flat sheet has to do
struct FlatJob {
    Sheet sheet;
    std::vector<kernel::FlatOutline> parts; // Where they lie on the sheet
    double width = 0.2;     // Of the cut
    double tabHeight = 0.0; // 0 when nothing may hold the parts
    double below = 0.0;     // How far under the sheet the tool may go. Router only
    double cutLength = 0.0; // Of the tool. 0 is not checked
    double tolerance = 0.05;
};

struct FlatReview {
    std::vector<Issue> issues;
    double seconds = 0.0;
    double cut = 0.0; // Length of all cuts
    int starts = 0;

    [[nodiscard]] bool IsBlocked() const noexcept;
};

/// Reads the finished program and follows the cut: it must go around each part, not into it, and in a good order.
[[nodiscard]] FlatReview ReviewFlatProgram(const std::string& text, const Machine& machine, const FlatJob& job);

} // namespace spark3d::machining
