#pragma once

#include <atomic>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace spark3d::solvers {

using LogCallback = std::function<void(const std::string& line)>;

struct SolverRunResult {
    bool ok = false;
    bool cancelled = false;
    int exitCode = -1;
    std::filesystem::path outputPath; // e.g. .frd result file for CalculiX
    std::string logText;
    std::string error;
};

struct CalculixJob {
    std::string jobName = "cantilever";
    std::filesystem::path workDir;
    std::filesystem::path ccxExecutable; // Auto-resolved from toolchains/ or PATH if empty
    LogCallback onLogLine;
    std::atomic<bool>* cancelToken = nullptr;
    unsigned threads = 0; // 0 uses every processor core. The equations are always solved on one.
};

struct OpenFoamJob {
    std::filesystem::path caseDir;
    std::filesystem::path mshFile; // Optional MSH 2.2 ASCII mesh to convert via gmshToFoam
    std::string solverName = "simpleFoam";
    std::filesystem::path openFoamBinDir; // Auto-resolved like ccxExecutable if empty
    LogCallback onLogLine;
    std::atomic<bool>* cancelToken = nullptr;
};

} // namespace spark3d::solvers
