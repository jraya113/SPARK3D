#include "spark3d/simulation/run_study.hpp"

#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/small_holes.hpp"
#include "spark3d/meshing/gmsh_mesher.hpp"
#include "spark3d/simulation/deck.hpp"
#include "spark3d/solvers/solver_runner.hpp"
#include "integrate.hpp"
#include "print_warping.hpp"
#include "recovery.hpp"
#include "vec.hpp"
#include "work_folder.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <functional>
#include <limits>
#include <utility>
#include <vector>

namespace spark3d::simulation {

namespace {

constexpr const char* kJob = "study";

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

/// Elements that are small enough for the heat spots, and that grow away from them.
std::function<double(const Vec3&)> SizeAroundSpots(const Study& study) {
    std::vector<std::pair<Vec3, double>> spots; // The middle and the radius
    for (const auto& load : study.loads) {
        if (load.kind == LoadKind::HeatSpot && Accepts(study.kind, load.kind)) {
            spots.emplace_back(load.at, 0.5 * load.diameter);
        }
    }
    if (spots.empty()) {
        return {};
    }
    return [spots](const Vec3& p) {
        double size = std::numeric_limits<double>::max();
        for (const auto& [middle, radius] : spots) {
            size = std::min(size, 0.6 * radius + 0.4 * std::max(0.0, Length(Minus(p, middle)) - radius));
        }
        return size;
    };
}

/// Fills the small holes that the study leaves out, and takes their faces out of it. Returns why that
/// is not possible, or nothing.
std::string LeaveOutHoles(RunRequest& request) {
    auto filled = kernel::FillSmallHoles(request.shape, request.study.leftOutHoles);
    if (!filled) {
        return filled.error + ". Set the size of the holes to leave out to 0 in Mesh Settings";
    }
    for (auto& [id, index] : request.faceIndices) {
        if (index >= 0 && static_cast<std::size_t>(index) < filled.value.faceIndices.size()) {
            index = filled.value.faceIndices[static_cast<std::size_t>(index)];
        }
    }
    std::string onlyOnHoles;
    const auto drop = [&](std::vector<std::string>& ids, const std::string& name) {
        if (ids.empty()) {
            return;
        }
        std::erase_if(ids, [&](const std::string& id) {
            const auto it = request.faceIndices.find(id);
            return it != request.faceIndices.end() && it->second < 0;
        });
        if (ids.empty()) {
            onlyOnHoles = "\"" + name + "\" is on a hole that is left out. Leave out smaller holes only, in Mesh Settings";
        }
    };
    for (auto& load : request.study.loads) {
        drop(load.faceIds, load.name);
    }
    for (auto& support : request.study.supports) {
        drop(support.faceIds, support.name);
    }
    std::string found = std::move(onlyOnHoles);
    std::erase_if(request.study.localSizes, [&](LocalSize& local) {
        drop(local.faceIds, {});
        return local.faceIds.empty();
    });
    onlyOnHoles = std::move(found);
    request.shape = std::move(filled.value.shape);
    return onlyOnHoles;
}

template <typename Lookup>
std::vector<SpotTemperature> TemperaturesOfSpots(const StudyResult& result, const Study& study, const Lookup& faceIndex) {
    std::vector<SpotTemperature> out;
    const auto& temperature = result.steps.front().temperature;
    if (temperature.size() != result.mesh.nodes.size()) {
        return out;
    }
    for (const auto& load : study.loads) {
        if (load.kind != LoadKind::HeatSpot || !Accepts(study.kind, load.kind)) {
            continue;
        }
        std::vector<int> faces;
        for (const auto& id : load.faceIds) {
            faces.push_back(faceIndex(id)); // BuildDeck has found all of them.
        }
        SpotTemperature spot{load.id, std::numeric_limits<double>::lowest()};
        ForEachPointNear(result.mesh, faces, load.at, 0.5 * load.diameter, [&](const SurfacePoint& p) {
            double here = 0.0;
            for (std::size_t i = 0; i < 6; ++i) {
                here += p.shape[i] * temperature[static_cast<std::size_t>((*p.triangle)[i])];
            }
            spot.celsius = std::max(spot.celsius, here);
        });
        out.push_back(spot);
    }
    return out;
}

void AddWarnings(StudyResult& result) {
    if (result.steps.empty() || result.steps.front().stress.empty()) {
        return;
    }
    const double yield = result.study.material.yieldMPa;
    const auto& first = result.steps.front();
    if (!first.layerUse.empty()) {
        const double layers = RangeOf(first.layerUse).high.value;
        const double along = RangeOf(first.use).high.value;
        if (yield > 0.0 && std::max(layers, along) > 1.0) {
            result.warnings.push_back(layers > along
                                          ? "The layers would come apart in places. Turn the part before printing, so that the "
                                            "load pulls along the layers, or make it thicker there"
                                          : "The plastic would break in places. Use more infill or thicker walls, or make the "
                                            "part thicker there");
        }
    } else if (yield > 0.0 && RangeOf(ValuesOf(result, 0, Quantity::VonMises)).high.value > yield) {
        result.warnings.push_back(
            "The stress is higher than the strength of the material in places. The part would bend for good or break "
            "there, and the real stress differs from the one shown");
    }
    if (SuggestedScale(result, 0) < 1.0) {
        result.warnings.push_back(
            "The part moves a lot compared with its size. The results are only exact for small movements");
    }
}

void AddWarpingWarnings(StudyResult& result) {
    if (result.warp->loose > 0.0) {
        result.warnings.push_back("The part comes off the print bed in places while it is printed. A brim, a warmer bed or warmer air around the part helps");
    }
    double most = 0.0;
    for (const auto& step : result.steps) {
        most = std::max(most, RangeOf(step.layerUse).high.value);
    }
    if (result.study.material.yieldMPa > 0.0 && most > 1.0) {
        result.warnings.push_back("The layers may split while the part cools. Warmer air around the part helps");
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

kernel::Result<StudyResult> RunStudy(const RunRequest& given) {
    using Out = kernel::Result<StudyResult>;
    RunRequest request = given;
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
    if (request.study.kind == StudyKind::Flow) {
        return RunFlow(request);
    }
    if (request.solver.empty() && !SolverIsInstalled()) {
        return Out::Failure("CalculiX, which does the calculation, is not installed");
    }

    stage(RunStage::Meshing);
    if (request.study.leftOutHoles > 0.0) {
        if (auto reason = LeaveOutHoles(request); !reason.empty()) {
            return Out::Failure(std::move(reason));
        }
    }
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
    options.sizeAt = SizeAroundSpots(request.study);
    auto mesh = meshing::GmshMesher::MeshSolid(request.shape, options);
    if (!mesh) {
        return Out::Failure(mesh.error);
    }
    if (cancelled()) {
        return Out::Failure({});
    }
    if (request.study.kind == StudyKind::Warping) {
        stage(RunStage::Solving);
        auto warped = RunWarping(request, std::move(mesh.value));
        if (!warped) {
            return warped;
        }
        warped.value.study = given.study;
        AddWarpingWarnings(warped.value);
        warped.value.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
        return warped;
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
    auto steps = ReadFrd(folder.Path() / (std::string(kJob) + ".frd"), (deck.value.printed ? deck.value.printed->mesh : mesh.value).nodes.size());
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
    result.study = given.study;
    result.mesh = std::move(mesh.value);
    result.steps = std::move(steps.value);
    if (deck.value.printed) {
        FindPrintedStress(result, *deck.value.printed);
        result.mesh = std::move(deck.value.printed->mesh);
    }
    if (request.study.kind == StudyKind::Stress || request.study.kind == StudyKind::HeatStress) {
        result.reactions = ReactionsOf(deck.value, result.steps.front());
        result.appliedForce = deck.value.totalForce;
    }
    result.massKg = deck.value.massKg;
    result.spots = TemperaturesOfSpots(result, request.study, lookup);
    AddWarnings(result);
    if (request.study.printing.on && !deck.value.printed) {
        result.warnings.push_back("Studies with heat take the printed part as solid plastic");
    }
    result.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    return Out::Success(std::move(result));
}

} // namespace spark3d::simulation
