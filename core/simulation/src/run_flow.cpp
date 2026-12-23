#include "spark3d/simulation/run_study.hpp"

#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/simulation/flow_case.hpp"
#include "spark3d/simulation/flow_space.hpp"
#include "spark3d/solvers/solver_runner.hpp"
#include "vec.hpp"
#include "work_folder.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <map>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

namespace spark3d::simulation {

namespace {

constexpr double kMetersPerMm = 1.0e-3;
constexpr double kLitersPerMinute = 1.0 / 60000.0; // In m3/s
constexpr double kPascal = 1000.0;                 // From kPa
constexpr double kPi = 3.14159265358979323846;
constexpr int kMostIterations = 1500;

// Below these Reynolds numbers the flow stays in orderly layers.
constexpr double kTurbulentInside = 2300.0;
constexpr double kTurbulentAround = 1000.0;

/// What decides about the size of the eddies in an opening: four times the area over the rim, which
/// is the diameter of a round one. In mm.
double HydraulicDiameter(const FlowMesh& mesh, const FlowMesh::Patch& patch) {
    std::map<std::pair<int, int>, int> edges;
    for (const auto& t : patch.triangles) {
        for (std::size_t k = 0; k < 3; ++k) {
            ++edges[std::minmax(t[k], t[(k + 1) % 3])];
        }
    }
    double rim = 0.0;
    for (const auto& [edge, uses] : edges) {
        if (uses == 1) {
            rim += Length(Minus(mesh.nodes[static_cast<std::size_t>(edge.first)], mesh.nodes[static_cast<std::size_t>(edge.second)]));
        }
    }
    return rim > 0.0 ? 4.0 * patch.size / rim : 0.0;
}

/// The size of the shadow of the body in parallel light along the wind, in mm2.
double ShadowOf(const FlowMesh& mesh, const Vec3& wind) {
    const Vec3 w = Unit(wind);
    const Vec3 u = Unit(Cross(w, std::abs(w.z) < 0.9 ? Vec3{0, 0, 1} : Vec3{1, 0, 0}));
    const Vec3 v = Cross(w, u);
    using Point = std::array<double, 2>;
    std::vector<std::array<Point, 3>> flat;
    Point low{1.0e30, 1.0e30};
    Point high{-1.0e30, -1.0e30};
    for (const auto& patch : mesh.patches) {
        for (const auto& t : patch.triangles) {
            if (patch.kind != FlowBoundary::Wall) {
                continue;
            }
            std::array<Point, 3> corners{};
            for (std::size_t k = 0; k < 3; ++k) {
                const Vec3& n = mesh.nodes[static_cast<std::size_t>(t[k])];
                corners[k] = {Dot(n, u), Dot(n, v)};
                for (std::size_t i = 0; i < 2; ++i) {
                    low[i] = std::min(low[i], corners[k][i]);
                    high[i] = std::max(high[i], corners[k][i]);
                }
            }
            flat.push_back(corners);
        }
    }
    constexpr int kCells = 600;
    const double step = std::max(high[0] - low[0], high[1] - low[1]) / kCells;
    if (flat.empty() || !(step > 0.0)) {
        return 0.0;
    }
    std::vector<bool> dark(static_cast<std::size_t>(kCells) * kCells, false);
    const auto cell = [&](double x, std::size_t i) { return std::clamp(static_cast<int>(std::floor((x - low[i]) / step)), 0, kCells - 1); };
    for (const auto& [a, b, c] : flat) {
        const double whole = (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
        if (whole == 0.0) {
            continue;
        }
        for (int i = cell(std::min({a[0], b[0], c[0]}), 0); i <= cell(std::max({a[0], b[0], c[0]}), 0); ++i) {
            for (int j = cell(std::min({a[1], b[1], c[1]}), 1); j <= cell(std::max({a[1], b[1], c[1]}), 1); ++j) {
                const double x = low[0] + (i + 0.5) * step - a[0];
                const double y = low[1] + (j + 0.5) * step - a[1];
                const double s = (x * (c[1] - a[1]) - y * (c[0] - a[0])) / whole;
                const double t = (y * (b[0] - a[0]) - x * (b[1] - a[1])) / whole;
                if (s >= 0.0 && t >= 0.0 && s + t <= 1.0) {
                    dark[static_cast<std::size_t>(i) * kCells + static_cast<std::size_t>(j)] = true;
                }
            }
        }
    }
    return static_cast<double>(std::count(dark.begin(), dark.end(), true)) * step * step;
}

const Load* WindOf(const Study& study) {
    const auto it = std::find_if(study.loads.begin(), study.loads.end(), [](const Load& l) { return l.kind == LoadKind::Wind; });
    return it == study.loads.end() ? nullptr : &*it;
}

bool IsOpening(LoadKind kind) {
    return kind == LoadKind::FlowSpeed || kind == LoadKind::FlowVolume || kind == LoadKind::FlowPressure;
}

// So many of the results that simpleFoam saves make one average.
constexpr std::size_t kAveraged = 4;

/// The average of `kAveraged` results, the last of which is `skip` before the end.
FlowTotals AverageOf(const std::vector<FlowTotals>& seen, std::size_t skip) {
    FlowTotals average = seen[seen.size() - 1 - skip];
    const double part = 1.0 / static_cast<double>(kAveraged);
    average.pressureForce = {};
    average.frictionForce = {};
    for (auto& opening : average.openings) {
        opening.flow = 0.0;
        opening.pressure = 0.0;
    }
    for (std::size_t i = 0; i < kAveraged; ++i) {
        const FlowTotals& one = seen[seen.size() - 1 - skip - i];
        average.pressureForce = Plus(average.pressureForce, Times(one.pressureForce, part));
        average.frictionForce = Plus(average.frictionForce, Times(one.frictionForce, part));
        for (std::size_t k = 0; k < average.openings.size() && k < one.openings.size(); ++k) {
            average.openings[k].flow += part * one.openings[k].flow;
            average.openings[k].pressure += part * one.openings[k].pressure;
        }
    }
    return average;
}

/// The number after "Time = " at the start of a line of simpleFoam.
std::optional<int> IterationIn(std::string_view line) {
    constexpr std::string_view kStart = "Time = ";
    if (!line.starts_with(kStart)) {
        return std::nullopt;
    }
    line.remove_prefix(kStart.size());
    int value = 0;
    const auto error = std::from_chars(line.data(), line.data() + line.size(), value).ec;
    return error == std::errc() ? std::optional(value) : std::nullopt;
}

std::string ReasonIn(const std::string& log) {
    if (log.find("sigFpe") != std::string::npos || log.find("Floating point exception") != std::string::npos) {
        return "The calculation did not settle and broke off. Try another element size, or check the speeds and the fluid";
    }
    const auto start = log.find("FOAM FATAL");
    if (start == std::string::npos) {
        return {};
    }
    std::string text = log.substr(start, 300);
    std::replace(text.begin(), text.end(), '\n', ' ');
    text.erase(std::unique(text.begin(), text.end(), [](char a, char b) { return a == ' ' && b == ' '; }), text.end());
    return text;
}

} // namespace

bool FlowSolverIsInstalled() {
#ifdef _WIN32
    return !solvers::SolverRunner::FindExecutable("simpleFoam.exe").empty();
#else
    return !solvers::SolverRunner::FindExecutable("simpleFoam").empty();
#endif
}

kernel::Result<StudyResult> RunFlow(const RunRequest& request) {
    using Out = kernel::Result<StudyResult>;
    const auto started = std::chrono::steady_clock::now();
    const auto stage = [&request](RunStage s) {
        if (request.onStage) {
            request.onStage(s);
        }
    };
    const auto cancelled = [&request]() { return request.cancel && request.cancel->load(); };
    const Study& study = request.study;
    if (auto missing = MissingInput(study); !missing.empty()) {
        return Out::Failure(std::move(missing));
    }
    if (request.solver.empty() && !FlowSolverIsInstalled()) {
        return Out::Failure("OpenFOAM, which calculates flows, is not installed. The manual says how to get it, under Simulate");
    }

    stage(RunStage::Meshing);
    const Load* wind = WindOf(study);
    const Vec3 windSpeed = wind ? Times(Unit(wind->direction), wind->magnitude) : Vec3{};
    std::vector<FlowOpening> openings;
    for (const auto& load : study.loads) {
        if (!IsOpening(load.kind)) {
            continue;
        }
        FlowOpening opening{load.id, {}};
        for (const auto& id : load.faceIds) {
            const auto it = request.faceIndices.find(id);
            if (it == request.faceIndices.end() || it->second < 0) {
                return Out::Failure("A face of " + load.name + " no longer exists");
            }
            opening.faceIndices.push_back(it->second);
        }
        openings.push_back(std::move(opening));
    }
    const auto space = wind ? SpaceAround(request.shape, windSpeed) : SpaceInside(request.shape, openings);
    if (!space) {
        return Out::Failure(space.error);
    }
    const auto box = kernel::KernelAdapter::ComputeBoundingBox(request.shape);
    if (!box) {
        return Out::Failure(box.error);
    }
    meshing::VolumeMeshOptions options;
    if (wind) {
        options = SizesAround(space.value, windSpeed, study.elementSize);
    } else {
        // A round opening of this area
        double smallest = 0.0;
        const auto faces = kernel::KernelAdapter::EnumerateFaces(space.value.shape);
        for (std::size_t i = 0; i < faces.size() && i < space.value.faces.size(); ++i) {
            const double diameter = std::sqrt(4.0 * faces[i].area / kPi);
            if (space.value.faces[i].kind == FlowBoundary::Opening && (smallest == 0.0 || diameter < smallest)) {
                smallest = diameter;
            }
        }
        options.size = study.elementSize > 0.0 ? study.elementSize : smallest / 9.0;
        options.minSize = 0.3 * options.size;
    }
    auto flowMesh = MeshFlow(space.value, options);
    if (cancelled()) {
        return Out::Failure({});
    }
    if (!flowMesh) {
        return Out::Failure(flowMesh.error);
    }

    FlowCase flow;
    flow.density = study.fluid.densityKgM3;
    flow.viscosity = study.fluid.viscosityMPas * 1.0e-3;
    flow.wind = windSpeed;
    flow.iterations = kMostIterations;
    double size = space.value.width; // mm, for the Reynolds number
    double speed = Length(windSpeed);
    if (!wind) {
        speed = 0.0;
        size = 0.0;
        double narrow = 0.0;
        double lowest = 1.0e30;
        double highest = -1.0e30;
        for (const auto& patch : flowMesh.value.patches) {
            const auto load = std::find_if(study.loads.begin(), study.loads.end(), [&](const Load& l) { return l.id == patch.loadId; });
            if (patch.kind != FlowBoundary::Opening || load == study.loads.end()) {
                continue;
            }
            FlowCondition condition{patch.loadId, load->kind == LoadKind::FlowPressure, 0.0, 0.0};
            const double diameter = HydraulicDiameter(flowMesh.value, patch);
            narrow = narrow == 0.0 ? diameter : std::min(narrow, diameter);
            if (condition.isPressure) {
                condition.pressure = load->magnitude * kPascal;
                lowest = std::min(lowest, condition.pressure);
                highest = std::max(highest, condition.pressure);
            } else {
                condition.speed = load->kind == LoadKind::FlowSpeed
                                      ? load->magnitude
                                      : load->magnitude * kLitersPerMinute / (patch.size * kMetersPerMm * kMetersPerMm);
                if (std::abs(condition.speed) >= speed) {
                    speed = std::abs(condition.speed);
                    size = diameter;
                }
            }
            flow.openings.push_back(condition);
        }
        if (speed == 0.0) {
            // Only pressures: the speed is limited by the inertia of the fluid, or by its viscosity.
            const double drop = highest - lowest;
            const double length = std::hypot(box.value.SizeX(), box.value.SizeY(), box.value.SizeZ()) * kMetersPerMm;
            const double across = narrow * kMetersPerMm;
            size = narrow;
            speed = std::min(std::sqrt(2.0 * drop / flow.density), drop * across * across / (32.0 * flow.viscosity * std::max(length, 1.0e-9)));
        }
    }
    const double reynolds = flow.density * speed * size * kMetersPerMm / flow.viscosity;
    flow.turbulent = reynolds > (wind ? kTurbulentAround : kTurbulentInside);
    flow.referenceSpeed = speed;
    flow.referenceSize = (wind ? 0.1 : 0.07) * size;
    flow.intensity = wind ? 0.01 : 0.05;

    stage(RunStage::Solving);
    const WorkFolder folder;
    if (folder.Path().empty()) {
        return Out::Failure("There is no folder for temporary files");
    }
    if (!WriteFlowCase(folder.Path(), flowMesh.value, flow)) {
        return Out::Failure("The input for OpenFOAM could not be written. The disk may be full");
    }
    // The solver goes on until its equations hardly change, which can take far longer than the
    // forces and pressures need to settle. So look at those whenever it saves them.
    // Behind a blunt body the flow swings back and forth for ever, and so do the forces, around
    // values that soon stay the same. So the averages over some time are compared as well.
    std::atomic<bool> stop = false;
    bool settled = false;
    bool swings = false;
    std::vector<FlowTotals> seen;
    int same = 0;
    solvers::OpenFoamJob job;
    job.caseDir = folder.Path();
    job.openFoamBinDir = request.solver.empty() ? std::filesystem::path{} : request.solver.parent_path();
    job.cancelToken = &stop;
    job.onLogLine = [&](const std::string& line) {
        if (cancelled()) {
            stop = true;
            return;
        }
        const auto iteration = IterationIn(line);
        if (!iteration) {
            return;
        }
        if (request.onIteration) {
            request.onIteration(*iteration, kMostIterations);
        }
        if (*iteration <= kFlowInterval || *iteration % kFlowInterval != 1) {
            return;
        }
        auto now = ReadFlowTotals(folder.Path(), flowMesh.value, flow);
        if (!now) {
            return;
        }
        same = !seen.empty() && SameTotals(seen.back(), now.value) ? same + 1 : 0;
        seen.push_back(std::move(now.value));
        if (same >= 2) {
            settled = true;
            stop = true;
        } else if (seen.size() >= 2 * kAveraged && SameTotals(AverageOf(seen, kAveraged), AverageOf(seen, 0))) {
            settled = true;
            swings = true;
            stop = true;
        }
    };
    const auto run = solvers::SolverRunner::RunOpenFoam(job);
    if (cancelled()) {
        return Out::Failure({});
    }
    if (!run.ok && !settled) {
        const auto reason = ReasonIn(run.logText);
        return Out::Failure("OpenFOAM could not solve the study. " + (reason.empty() ? run.error : reason));
    }
    settled = settled || run.logText.find("solution converged") != std::string::npos;

    stage(RunStage::Reading);
    auto read = ReadFlow(folder.Path(), std::move(flowMesh.value), flow);
    if (!read) {
        return Out::Failure(read.error);
    }
    StudyResult result;
    result.study = study;
    result.steps.resize(1);
    auto& found = read.value;
    found.reynolds = reynolds;
    found.settled = settled;
    if ((swings || !settled) && seen.size() >= kAveraged) {
        // One moment says little about forces that go up and down.
        const auto average = AverageOf(seen, 0);
        found.totals.pressureForce = average.pressureForce;
        found.totals.frictionForce = average.frictionForce;
        found.totals.openings = average.openings;
    }
    double fastest = 0.0;
    for (const auto& v : found.velocity) {
        fastest = std::max(fastest, Length(v));
    }
    if (wind) {
        found.referenceArea = ShadowOf(found.mesh, windSpeed);
    }
    if (!settled) {
        result.warnings.push_back(
            "The flow did not become steady. It may swing back and forth in reality. The forces and flows are averages over the "
            "last iterations, and the pictures show one moment");
    }
    if (flow.density < 50.0 && fastest > 100.0) {
        result.warnings.push_back(
            "The speed is so high that the gas would be squeezed together, which this calculation leaves out. The results are not exact");
    }
    result.flow = std::move(found);
    result.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
    return Out::Success(std::move(result));
}

} // namespace spark3d::simulation
