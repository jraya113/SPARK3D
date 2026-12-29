#pragma once

#include "spark3d/solvers/solver_types.hpp"

#include <atomic>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::solvers {

/// One calculation, for any solver.
struct SolverJob {
    std::filesystem::path workDir;    // Holds the input, and gets the results
    std::string name;                 // CalculiX: the input file without its ending. OpenFOAM: the program, or empty for simpleFoam
    std::filesystem::path meshFile;   // OpenFOAM only: a mesh to convert first. Optional
    std::filesystem::path executable; // Empty looks for the solver
    LogCallback onLogLine;            // Called from the thread of the run
    std::atomic<bool>* cancelToken = nullptr;
    unsigned threads = 0; // 0 uses every processor core, where the solver can
};

/// A solver that runs as a program of its own. Solvers under the GPL or AGPL must never be linked
/// into SPARK3D, so this interface knows only files, lines of text and exit codes.
class ISolverBackend {
public:
    ISolverBackend() = default;
    virtual ~ISolverBackend() = default;
    ISolverBackend(const ISolverBackend&) = delete;
    ISolverBackend& operator=(const ISolverBackend&) = delete;

    /// Never changes, such as "calculix".
    [[nodiscard]] virtual std::string_view Id() const noexcept = 0;
    /// For the user.
    [[nodiscard]] virtual std::string_view Name() const noexcept = 0;
    [[nodiscard]] virtual bool IsInstalled() const = 0;
    /// Waits until the solver is done. A cancelled run has `cancelled` set.
    [[nodiscard]] virtual SolverRunResult Run(const SolverJob& job) const = 0;
};

inline constexpr std::string_view kCalculixId = "calculix";
inline constexpr std::string_view kOpenFoamId = "openfoam";

/// The solvers that a program can use, by their ID.
class SolverRegistry {
public:
    /// CalculiX and OpenFOAM.
    [[nodiscard]] static const SolverRegistry& Standard();

    /// False when there is one with the same ID already, or `solver` is empty.
    bool Add(std::unique_ptr<ISolverBackend> solver);
    /// Null when there is none with this ID.
    [[nodiscard]] const ISolverBackend* Find(std::string_view id) const noexcept;
    [[nodiscard]] std::vector<const ISolverBackend*> All() const;
    /// Fails with a reason for the user when the solver is unknown.
    [[nodiscard]] SolverRunResult Run(std::string_view id, const SolverJob& job) const;

private:
    std::vector<std::unique_ptr<ISolverBackend>> solvers_;
};

} // namespace spark3d::solvers
