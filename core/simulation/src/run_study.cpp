#include "spark3d/simulation/run_study.hpp"

#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/meshing/gmsh_mesher.hpp"
#include "spark3d/simulation/deck.hpp"
#include "spark3d/solvers/solver_runner.hpp"
#include "vec.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <random>
#include <system_error>
#include <utility>

namespace spark3d::simulation {

namespace {

constexpr const char* kJob = "study";

/// A new empty folder that is deleted with everything in it.
class WorkFolder {
public:
    WorkFolder() {
        std::random_device random;
        std::error_code ec;
        const auto root = std::filesystem::temp_directory_path(ec);
        for (int i = 0; i < 10 && path_.empty() && !ec; ++i) {
            const auto candidate = root / ("spark3d-study-" + std::to_string(random()));
            if (std::filesystem::create_directory(candidate, ec)) {
                path_ = candidate;
            }
        }
    }
    ~WorkFolder() {
        std::error_code ec;
        if (!path_.empty()) {
            std::filesystem::remove_all(path_, ec);
        }
    }
    WorkFolder(const WorkFolder&) = delete;
    WorkFolder& operator=(const WorkFolder&) = delete;
    [[nodiscard]] const std::filesystem::path& Path() const { return path_; }

private:
    std::filesystem::path path_;
};

/// The first error in the output of CalculiX.
std::string ReasonIn(const std::string& log) {
    const auto start = log.find("*ERROR");
    if (start == std::string::npos) {
        return {};
    }
    std::string text = log.substr(start, 300);
    std::replace(text.begin(), text.end(), '\n', ' ');
    std::replace(text.begin(), text.end(), '\r', ' ');
    text.erase(std::unique(text.begin(), text.end(), [](char a, char b) { return a == ' ' && b == ' '; }), text.end());
    return text;
}

std::vector<Reaction> ReactionsOf(const Deck& deck, const ResultStep& step) {
    std::vector<Reaction> out;
    if (step.force.size() != deck.nodeLoads.size()) {
        return out;
    }
    for (const auto& support : deck.supports) {
        Reaction r{support.supportId, {}};
        for (const int n : support.nodes) {
            const auto i = static_cast<std::size_t>(n);
            r.force = Plus(r.force, Minus(step.force[i], deck.nodeLoads[i]));
        }
        out.push_back(r);
    }
    return out;
}

void AddWarnings(StudyResult& result) {
    if (result.steps.empty() || result.steps.front().stress.empty()) {
        return;
    }
    const double yield = result.study.material.yieldMPa;
    if (yield > 0.0 && RangeOf(ValuesOf(result, 0, Quantity::VonMises)).high.value > yield) {
        result.warnings.push_back(
            "The stress is higher than the strength of the material in places. The part would bend for good or break "
            "there, and the real stress differs from the one shown");
    }
    if (SuggestedScale(result, 0) < 1.0) {
        result.warnings.push_back(
            "The part moves a lot compared with its size. The results are only exact for small movements");
    }
}

} // namespace

bool SolverIsInstalled() {
#ifdef _WIN32
    return !solvers::SolverRunner::FindExecutable("ccx.exe").empty() ||
           !solvers::SolverRunner::FindExecutable("ccx_static.exe").empty();
#else
    return !solvers::SolverRunner::FindExecutable("ccx").empty();
#endif
}

double AutomaticElementSize(const kernel::Shape& shape) {
    const auto box = kernel::KernelAdapter::ComputeBoundingBox(shape);
    const auto volume = kernel::KernelAdapter::ComputeVolume(shape);
    double area = 0.0;
    for (const auto& face : kernel::KernelAdapter::EnumerateFaces(shape)) {
        area += face.area;
    }
    if (!box || !volume || !(area > 0.0)) {
        return 5.0;
    }
    const double diagonal = std::hypot(box.value.SizeX(), box.value.SizeY(), box.value.SizeZ());
    // Twice the volume over the surface is the thickness of a plate.
    const double thickness = 2.0 * std::abs(volume.value) / area;
    return std::clamp(1.2 * thickness, diagonal / 50.0, diagonal / 12.0);
}

kernel::Result<StudyResult> RunStudy(const RunRequest& request) {
    using Out = kernel::Result<StudyResult>;
    const auto started = std::chrono::steady_clock::now();
    const auto stage = [&request](RunStage s) {
        if (request.onStage) {
            request.onStage(s);
        }
    };
    const auto cancelled = [&request]() { return request.cancel && request.cancel->load(); };
    if (auto missing = MissingInput(request.study); !missing.empty()) {
        return Out::Failure(std::move(missing));
    }
    if (request.solver.empty() && !SolverIsInstalled()) {
        return Out::Failure("CalculiX, which does the calculation, is not installed");
    }

    stage(RunStage::Meshing);
    const auto lookup = [&request](std::string_view id) {
        const auto it = request.faceIndices.find(std::string(id));
        return it == request.faceIndices.end() ? -1 : it->second;
    };
    meshing::VolumeMeshOptions options;
    options.size = request.study.elementSize > 0.0 ? request.study.elementSize : AutomaticElementSize(request.shape);
    for (const auto& local : request.study.localSizes) {
        meshing::FaceMeshSize faces{{}, local.size};
        for (const auto& id : local.faceIds) {
            if (const int index = lookup(id); index >= 0) {
                faces.faceIndices.push_back(index);
            }
        }
        options.faceSizes.push_back(std::move(faces));
    }
    auto mesh = meshing::GmshMesher::MeshSolid(request.shape, options);
    if (!mesh) {
        return Out::Failure(mesh.error);
    }
    if (cancelled()) {
        return Out::Failure({});
    }
    auto deck = BuildDeck(request.study, mesh.value, lookup);
    if (!deck) {
        return Out::Failure(deck.error);
    }

    stage(RunStage::Solving);
    const WorkFolder folder;
    if (folder.Path().empty()) {
        return Out::Failure("There is no folder for temporary files");
    }
    {
        std::ofstream file(folder.Path() / (std::string(kJob) + ".inp"), std::ios::binary);
        file << deck.value.text;
        file.close();
        if (!file) {
            return Out::Failure("The input for CalculiX could not be written. The disk may be full");
        }
        deck.value.text.clear();
        deck.value.text.shrink_to_fit();
    }
    solvers::CalculixJob job;
    job.jobName = kJob;
    job.workDir = folder.Path();
    job.ccxExecutable = request.solver;
    job.cancelToken = request.cancel;
    if (request.study.kind == StudyKind::Vibration || request.study.kind == StudyKind::Buckling) {
        job.threads = 1; // CalculiX 2.21 now and then finds wrong shapes with more.
    }
    const auto run = solvers::SolverRunner::RunCalculix(job);
    if (run.cancelled) {
        return Out::Failure({});
    }
    if (const auto reason = ReasonIn(run.logText); !run.ok || !reason.empty()) {
        return Out::Failure("CalculiX could not solve the study. " + (reason.empty() ? run.error : reason));
    }

    stage(RunStage::Reading);
    auto steps = ReadFrd(folder.Path() / (std::string(kJob) + ".frd"), mesh.value.nodes.size());
    if (!steps) {
        return Out::Failure(steps.error);
    }
    if (request.study.kind == StudyKind::Buckling) {
        steps.value.erase(steps.value.begin()); // The state before buckling comes first.
        if (steps.value.empty()) {
            return Out::Failure("CalculiX found no way in which the part buckles");
        }
    }
    StudyResult result;
    result.study = request.study;
    result.mesh = std::move(mesh.value);
    result.steps = std::move(steps.value);
    if (request.study.kind == StudyKind::Stress || request.study.kind == StudyKind::HeatStress) {
        result.reactions = ReactionsOf(deck.value, result.steps.front());
        result.appliedForce = deck.value.totalForce;
    }
    result.massKg = deck.value.massKg;
    AddWarnings(result);
    result.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    return Out::Success(std::move(result));
}

} // namespace spark3d::simulation
