#pragma once

#include "spark3d/machining/machine.hpp"
#include "spark3d/machining/mill_paths.hpp"

#include <string>
#include <vector>

namespace spark3d::machining {

/// A file for the machine
struct ProgramFile {
    std::string name; // Without an ending. Only signs that every machine can read
    std::string text;
    std::vector<int> tools; // The tools that have to be in the machine for it, in their order
};

struct WriterOptions {
    std::string name;      // Of the job. It gets into the remarks and the file names
    int zeroPoint = 54;    // G54 to G59, the zero point that the machine uses
    double spinUp = 3.0;   // How long the spindle gets to reach its speed, in seconds
};

/// Programs for the paths in their order. A machine that cannot change its tools gets one file for each tool.
[[nodiscard]] std::vector<ProgramFile> WriteMillPrograms(const std::vector<OperationPath>& paths,
                                                         const std::vector<Operation>& operations,
                                                         const std::vector<Tool>& tools, const Machine& machine,
                                                         const WriterOptions& options);

} // namespace spark3d::machining
