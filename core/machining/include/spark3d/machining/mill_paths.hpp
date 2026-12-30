#pragma once

#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/machining/cut_grid.hpp"
#include "spark3d/machining/machine.hpp"
#include "spark3d/machining/program_reader.hpp"

#include <atomic>
#include <string>
#include <vector>

namespace spark3d::machining {

enum class OperationKind {
    Roughing,  // Removes most of the material, level by level
    Waterline, // Goes around the part at each level. For steep walls
    Raster,    // Goes over the part in lines beside each other. For flat and slightly curved faces
};

/// Lengths in mm, feeds in mm/min
struct Operation {
    OperationKind kind = OperationKind::Roughing;
    int tool = 1; // Its number
    double stepover = 2.5;   // Between lines beside each other. Not for Waterline
    double stepdown = 2.0;   // Between levels. Not for Raster
    double allowance = 0.0;  // Material that stays on the part
    double angle = 0.0;      // Of the lines to the X axis, in degrees. Raster only
    double steepFrom = 45.0; // Goes only around walls that are steeper than this, in degrees. Waterline only
    double feed = 1000.0;
    double plunge = 300.0;   // The feed straight down
    double spindle = 18000.0;
    bool active = true;
};

/// Why the operation cannot run with this tool, or nothing
[[nodiscard]] std::string ProblemOf(const Operation& operation, const Tool& tool);

/// Everything in the coordinates of the program: the tool comes from above, along -Z.
struct MillTask {
    kernel::Triangles part;
    Stock stock;        // Before the first operation
    double floor = 0.0; // The tip goes no deeper than this
    std::vector<Tool> tools;
    std::vector<Operation> operations;
};

struct OperationPath {
    std::size_t operation = 0; // Which of the operations
    std::vector<Motion> motions; // Begins and ends above the block
};

struct MillPaths {
    std::vector<OperationPath> paths;
    std::vector<std::string> notes; // What the user should know, as sentences
    std::string problem;            // Why there are none
};

/// The way of the tool for each active operation. Stops early, without a usable result, when `cancel` becomes true.
[[nodiscard]] MillPaths MakeMillPaths(const MillTask& task, const std::atomic<bool>* cancel = nullptr);

} // namespace spark3d::machining
