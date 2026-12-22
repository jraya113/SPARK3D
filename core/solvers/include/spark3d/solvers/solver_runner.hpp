#pragma once

#include "spark3d/solvers/solver_types.hpp"

#include <filesystem>
#include <string>

namespace spark3d::solvers {

/// Headless out-of-process solver runners for stock CalculiX (ccx) and OpenFOAM
/// with live stdout/stderr streaming and clean cancellation. Zero Qt dependencies.
class SolverRunner {
public:
    /// Appends material, boundary conditions, tip load, and output requests to a
    /// structured cantilever beam .inp file (with SOLID, FIXED, LOAD sets).
    static bool WriteCantileverDeck(
        const std::filesystem::path& meshInpPath,
        const std::filesystem::path& deckInpPath,
        double youngModulusMPa = 210000.0,
        double poissonRatio = 0.3,
        double totalTipLoadN = -1000.0);

    [[nodiscard]] static SolverRunResult RunCalculix(const CalculixJob& job);
    [[nodiscard]] static SolverRunResult RunOpenFoam(const OpenFoamJob& job);

    /// Searches `hintDir`, then SPARK3D_TOOLCHAINS_DIR or toolchains/ next to the application,
    /// then PATH. The current folder is never searched. Returns an empty path if not found.
    [[nodiscard]] static std::filesystem::path FindExecutable(
        const std::string& name,
        const std::filesystem::path& hintDir = {});
};

} // namespace spark3d::solvers
