#include "spark3d/solvers/solver_backend.hpp"

#include "spark3d/solvers/solver_runner.hpp"

#include <algorithm>
#include <initializer_list>
#include <utility>

namespace spark3d::solvers {

namespace {

bool IsOnThisComputer(std::initializer_list<const char*> programs) {
    return std::any_of(programs.begin(), programs.end(), [](const char* name) { return !SolverRunner::FindExecutable(name).empty(); });
}

class CalculixBackend final : public ISolverBackend {
public:
    [[nodiscard]] std::string_view Id() const noexcept override { return kCalculixId; }
    [[nodiscard]] std::string_view Name() const noexcept override { return "CalculiX"; }
    [[nodiscard]] bool IsInstalled() const override {
#ifdef _WIN32
        return IsOnThisComputer({"ccx.exe", "ccx_static.exe"});
#else
        return IsOnThisComputer({"ccx"});
#endif
    }
    [[nodiscard]] SolverRunResult Run(const SolverJob& job) const override {
        return SolverRunner::RunCalculix({job.name, job.workDir, job.executable, job.onLogLine, job.cancelToken, job.threads});
    }
};

class OpenFoamBackend final : public ISolverBackend {
public:
    [[nodiscard]] std::string_view Id() const noexcept override { return kOpenFoamId; }
    [[nodiscard]] std::string_view Name() const noexcept override { return "OpenFOAM"; }
    [[nodiscard]] bool IsInstalled() const override {
#ifdef _WIN32
        return IsOnThisComputer({"simpleFoam.exe"});
#else
        return IsOnThisComputer({"simpleFoam"});
#endif
    }
    [[nodiscard]] SolverRunResult Run(const SolverJob& job) const override {
        OpenFoamJob own;
        own.caseDir = job.workDir;
        own.mshFile = job.meshFile;
        if (!job.name.empty()) {
            own.solverName = job.name;
        }
        own.openFoamBinDir = job.executable.parent_path();
        own.onLogLine = job.onLogLine;
        own.cancelToken = job.cancelToken;
        return SolverRunner::RunOpenFoam(own);
    }
};

} // namespace

const SolverRegistry& SolverRegistry::Standard() {
    static const SolverRegistry registry = [] {
        SolverRegistry all;
        all.Add(std::make_unique<CalculixBackend>());
        all.Add(std::make_unique<OpenFoamBackend>());
        return all;
    }();
    return registry;
}

bool SolverRegistry::Add(std::unique_ptr<ISolverBackend> solver) {
    if (!solver || Find(solver->Id())) {
        return false;
    }
    solvers_.push_back(std::move(solver));
    return true;
}

const ISolverBackend* SolverRegistry::Find(std::string_view id) const noexcept {
    const auto it = std::find_if(solvers_.begin(), solvers_.end(), [id](const auto& s) { return s->Id() == id; });
    return it == solvers_.end() ? nullptr : it->get();
}

std::vector<const ISolverBackend*> SolverRegistry::All() const {
    std::vector<const ISolverBackend*> out;
    out.reserve(solvers_.size());
    for (const auto& solver : solvers_) {
        out.push_back(solver.get());
    }
    return out;
}

SolverRunResult SolverRegistry::Run(std::string_view id, const SolverJob& job) const {
    if (const auto* solver = Find(id)) {
        return solver->Run(job);
    }
    SolverRunResult failed;
    failed.error = "There is no solver with the name " + std::string(id);
    return failed;
}

} // namespace spark3d::solvers
