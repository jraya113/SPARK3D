#include "spark3d/simulation/run_study.hpp"

#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/small_holes.hpp"
#include "spark3d/meshing/gmsh_mesher.hpp"
#include "spark3d/simulation/deck.hpp"
#include "spark3d/solvers/solver_runner.hpp"
#include "contact_answers.hpp"
#include "contact_forces.hpp"
#include "impact.hpp"
#include "integrate.hpp"
#include "print_warping.hpp"
#include "recovery.hpp"
#include "vec.hpp"
#include "weld_fatigue.hpp"
#include "weld_strength.hpp"
#include "work_folder.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <functional>
#include <limits>
#include <new>
#include <optional>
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

/// Elements that are small enough for the heat spots and for the places that need finer ones, and that grow away from them.
std::function<double(const Vec3&)> SizeAroundSpots(const RunRequest& request) {
    const Study& study = request.study;
    std::vector<std::pair<Vec3, double>> spots; // The middle and the radius
    for (const auto& load : study.loads) {
        if (load.kind == LoadKind::HeatSpot && Accepts(study.kind, load.kind)) {
            spots.emplace_back(load.at, 0.5 * load.diameter);
        }
    }
    if (spots.empty() && request.finer.empty()) {
        return {};
    }
    return [spots, finer = request.finer](const Vec3& p) {
        double size = std::numeric_limits<double>::max();
        for (const auto& [middle, radius] : spots) {
            size = std::min(size, 0.6 * radius + 0.4 * std::max(0.0, Length(Minus(p, middle)) - radius));
        }
        for (const auto& place : finer) {
            size = std::min(size, place.size + 0.35 * std::max(0.0, Length(Minus(p, place.at)) - 2.0 * place.size));
        }
        return size;
    };
}

/// Fills the small holes that the study leaves out, and takes their faces out of it. Returns why that
/// is not possible, or nothing.
std::string LeaveOutHoles(RunRequest& request) {
    const auto bodies = BodiesOf(request.study);
    for (std::size_t part = 0; part < bodies.size(); ++part) {
        auto& shape = part == 0 ? request.shape : request.others.at(part - 1);
        auto filled = kernel::FillSmallHoles(shape, request.study.leftOutHoles);
        if (!filled) {
            return filled.error + ". Set the size of the holes to leave out to 0 in Mesh Settings";
        }
        for (auto& [key, index] : request.faceIndices) {
            if (index >= 0 && static_cast<std::size_t>(index) < filled.value.faceIndices.size() &&
                BodyAndFace(request.study, key).bodyId == bodies[part]) {
                index = filled.value.faceIndices[static_cast<std::size_t>(index)];
            }
        }
        shape = std::move(filled.value.shape);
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
    return found;
}

using SizeByPlace = std::function<double(const Vec3&)>;

SizeByPlace SmallerOf(SizeByPlace a, SizeByPlace b) {
    if (!a || !b) {
        return a ? a : b;
    }
    return [a = std::move(a), b = std::move(b)](const Vec3& p) { return std::min(a(p), b(p)); };
}

/// Divides each body into elements and puts them into one mesh.
kernel::Result<meshing::VolumeMesh> MeshParts(const RunRequest& request, bool isAboutCracks, std::vector<MeshPart>& parts) {
    const auto bodies = BodiesOf(request.study);
    meshing::VolumeMesh all;
    for (std::size_t part = 0; part < bodies.size(); ++part) {
        const auto& shape = part == 0 ? request.shape : request.others.at(part - 1);
        const auto& name = part < request.names.size() ? request.names[part] : bodies[part];
        meshing::VolumeMeshOptions options;
        options.size = request.study.elementSize > 0.0 ? request.study.elementSize : AutomaticElementSize(shape);
        if (const double most = WeldElementSize(shape, bodies[part], request.welds); most > 0.0) {
            options.size = std::min(options.size, most);
        }
        if (request.study.kind == StudyKind::Impact) {
            // The smallest element sets the step in time for all of them, so small rounds get few.
            options.minSize = 0.4 * options.size;
            options.elementsAroundCircle = 8;
        }
        for (const auto& local : request.study.localSizes) {
            meshing::FaceMeshSize faces{{}, local.size};
            for (const auto& key : local.faceIds) {
                const auto it = request.faceIndices.find(key);
                if (it != request.faceIndices.end() && it->second >= 0 && BodyAndFace(request.study, key).bodyId == bodies[part]) {
                    faces.faceIndices.push_back(it->second);
                }
            }
            if (!faces.faceIndices.empty()) {
                options.faceSizes.push_back(std::move(faces));
            }
        }
        for (const auto& place : request.finer) {
            options.minSize = std::min(options.minSize > 0.0 ? options.minSize : 0.1 * options.size, 0.5 * place.size);
        }
        options.sizeAt = SizeAroundSpots(request);
        if (isAboutCracks) {
            options.sizeAt = SmallerOf(std::move(options.sizeAt), SizeAtWelds(request.welds, options.size));
        }
        auto mesh = meshing::GmshMesher::MeshSolid(shape, options);
        if (!mesh) {
            mesh.error = bodies.size() > 1 ? name + ": " + mesh.error : mesh.error;
            return mesh;
        }
        auto& own = mesh.value;
        parts.push_back({bodies[part],
                         name,
                         {all.nodes.size(), all.nodes.size() + own.nodes.size()},
                         {all.elements.size(), all.elements.size() + own.elements.size()},
                         {all.faces.size(), all.faces.size() + own.faces.size()}});
        if (part == 0) {
            all = std::move(own);
            continue;
        }
        const int shift = static_cast<int>(all.nodes.size());
        all.nodes.insert(all.nodes.end(), own.nodes.begin(), own.nodes.end());
        for (auto& e : own.elements) {
            std::for_each(e.begin(), e.end(), [shift](int& n) { n += shift; });
        }
        all.elements.insert(all.elements.end(), own.elements.begin(), own.elements.end());
        for (auto& face : own.faces) {
            for (auto& t : face.triangles) {
                std::for_each(t.begin(), t.end(), [shift](int& n) { n += shift; });
            }
            std::for_each(face.nodes.begin(), face.nodes.end(), [shift](int& n) { n += shift; });
            all.faces.push_back(std::move(face));
        }
        all.straightened += own.straightened;
        if (request.cancel && request.cancel->load()) {
            return kernel::Result<meshing::VolumeMesh>::Failure({});
        }
    }
    return kernel::Result<meshing::VolumeMesh>::Success(std::move(all));
}

/// The forces of contacts that CalculiX solved. Where the elements don't give them, the stress in the surfaces gives an
/// estimate, and the forces on each part must add up to zero. `reactions` holds what the supports do to each node.
void FindContactForces(StudyResult& result, const Deck& deck, const std::vector<Vec3>& reactions) {
    const auto& stress = result.steps.front().stress;
    if (stress.empty() || std::none_of(deck.pairs.begin(), deck.pairs.end(), [](const auto& p) { return p.solved; })) {
        return;
    }
    for (std::size_t i = 0; i < deck.pairs.size(); ++i) {
        if (!deck.pairs[i].solved) {
            continue;
        }
        auto& sum = result.contacts[i].force;
        if (const auto force = ForceOnFaces(result, deck, deck.pairs[i].follower, deck.pairs[i].followerFaces)) {
            sum = *force;
            continue;
        }
        ForEachPoint(result.mesh, deck.pairs[i].followerFaces, [&](const SurfacePoint& p) {
            Stress s{};
            for (std::size_t n = 0; n < 6; ++n) {
                for (std::size_t k = 0; k < 6; ++k) {
                    s[k] += p.shape[n] * stress[static_cast<std::size_t>((*p.triangle)[n])][k];
                }
            }
            const Vec3& n = p.normal;
            sum = Plus(sum, Times({s[0] * n.x + s[3] * n.y + s[5] * n.z, s[3] * n.x + s[1] * n.y + s[4] * n.z, s[5] * n.x + s[4] * n.y + s[2] * n.z}, p.area));
        });
    }
    std::vector<Vec3> outside(result.parts.size());
    std::vector<int> open(result.parts.size(), 0); // The number of contacts whose force is an estimate
    for (std::size_t p = 0; p < outside.size(); ++p) {
        for (std::size_t n = result.parts[p].nodes.begin; n < result.parts[p].nodes.end; ++n) {
            outside[p] = Plus(outside[p], Plus(deck.nodeLoads[n], reactions[n]));
        }
    }
    for (const auto& pair : deck.pairs) {
        open[pair.follower] += pair.solved ? 1 : 0;
        open[pair.leader] += pair.solved ? 1 : 0;
    }
    for (int round = 0; round < 2000; ++round) {
        double change = 0.0;
        double size = 0.0;
        for (std::size_t p = 0; p < outside.size(); ++p) {
            if (open[p] == 0) {
                continue;
            }
            Vec3 sum = outside[p];
            for (std::size_t i = 0; i < deck.pairs.size(); ++i) {
                const auto& pair = deck.pairs[i];
                if (pair.follower == p || pair.leader == p) {
                    sum = Plus(sum, Times(result.contacts[i].force, pair.follower == p ? 1.0 : -1.0));
                }
            }
            for (std::size_t i = 0; i < deck.pairs.size(); ++i) {
                const auto& pair = deck.pairs[i];
                if (pair.solved && (pair.follower == p || pair.leader == p)) {
                    auto& force = result.contacts[i].force;
                    force = Minus(force, Times(sum, (pair.follower == p ? 1.0 : -1.0) / open[p]));
                }
            }
            change = std::max(change, Length(sum));
            size = std::max(size, Length(outside[p]));
        }
        if (change <= 1.0e-6 * size) {
            break;
        }
    }
}

/// Finds what the parts and the supports do to each other, from the forces that are left at the nodes. Returns what
/// passes from node to surface in glued contacts.
std::vector<GlueForce> AddForces(StudyResult& result, const Deck& deck) {
    std::vector<GlueForce> glue;
    const auto& step = result.steps.front();
    if (step.force.size() != deck.nodeLoads.size()) {
        return glue;
    }
    for (const auto& pair : deck.pairs) {
        result.contacts.push_back({{result.parts[pair.follower].bodyId, result.parts[pair.leader].bodyId}, pair.kind, {}});
    }
    std::vector<Vec3> left(step.force.size());
    for (std::size_t i = 0; i < left.size(); ++i) {
        left[i] = Minus(step.force[i], deck.nodeLoads[i]);
    }
    for (const auto& tie : deck.ties) {
        auto& own = left[static_cast<std::size_t>(tie.node)];
        const double force = Dot(own, tie.direction);
        own = Minus(own, Times(tie.direction, force));
        auto& sum = result.contacts[tie.pair].force;
        sum = Plus(sum, Times(tie.direction, force));
        glue.push_back({deck.pairs[tie.pair].follower, deck.pairs[tie.pair].leader, result.mesh.nodes[static_cast<std::size_t>(tie.node)], Times(tie.direction, force)});
        for (const auto& term : tie.terms) {
            auto& other = left[static_cast<std::size_t>(term.node)];
            (term.axis == 0 ? other.x : term.axis == 1 ? other.y : other.z) += force * term.factor;
        }
    }
    for (const auto& bolt : deck.bolts) { // What the two sides of the cut do to each other
        for (const int n : bolt.nodes) {
            left[static_cast<std::size_t>(n)] = {};
        }
    }
    FindContactForces(result, deck, left);
    for (const auto& support : deck.supports) {
        Reaction r{support.supportId, {}};
        for (const int n : support.nodes) {
            r.force = Plus(r.force, left[static_cast<std::size_t>(n)]);
        }
        result.reactions.push_back(r);
    }
    return glue;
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
    } else if (!first.stretch.empty()) {
        for (std::size_t p = 0; p < std::max<std::size_t>(result.parts.size(), 1); ++p) {
            const Material& m = MaterialOf(result.study, p);
            const auto range = result.parts.empty() ? MeshPart::Range{0, first.stretch.size()} : result.parts[p].nodes;
            double most = 0.0;
            for (std::size_t n = range.begin; n < range.end; ++n) {
                most = std::max(most, first.stretch[n]);
            }
            if (m.breakStretch > 0.0 && most > std::log1p(m.breakStretch)) {
                result.warnings.push_back((result.parts.size() > 1 ? result.parts[p].name : std::string("The part")) +
                                          " stretches more than its material can take, so it would break there");
            }
        }
    } else if (const auto safety = ValuesOf(result, 0, Quantity::Safety); !safety.empty() && RangeOf(safety).low.value < 1.0) {
        result.warnings.push_back(
            "The stress is higher than the strength of the material in places. The part would bend for good or break "
            "there, and the real stress differs from the one shown");
    }
    if (SuggestedScale(result, 0) < 1.0 && !result.study.largeMovement && !result.impact) {
        result.warnings.push_back("The part moves a lot compared with its size. The results are only exact for small movements. Turn on "
                                  "large movements in Edit Study");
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

namespace {

/// Runs a study with CalculiX
class StudyRun {
public:
    explicit StudyRun(const RunRequest& given) : given_(given) {}

    kernel::Result<StudyResult> Run();

private:
    using Out = kernel::Result<StudyResult>;

    void Stage(RunStage s);
    bool Cancelled();
    std::optional<kernel::Result<StudyResult>> MakeDeck();
    int Lookup(std::string_view key);
    std::string RunSolver();
    kernel::Result<StudyResult> ReadResults();

    const RunRequest& given_;
    RunRequest request_;
    std::chrono::steady_clock::time_point started_;
    std::vector<MeshPart> parts_;
    kernel::Result<meshing::VolumeMesh> mesh_;
    kernel::Result<Deck> deck_;
    WorkFolder folder_;
};

kernel::Result<StudyResult> StudyRun::Run() {
    request_ = given_;
    started_ = std::chrono::steady_clock::now();
    if (auto missing = MissingInput(request_.study); !missing.empty()) {
        return Out::Failure(std::move(missing));
    }
    if (request_.study.kind == StudyKind::Fatigue) {
        request_.study = StressStudyOf(request_.study);
    }
    if (request_.study.kind == StudyKind::Flow) {
        return RunFlow(request_);
    }
    if (request_.study.kind == StudyKind::Cooling) {
        return RunCooling(request_);
    }
    if (request_.study.kind != StudyKind::Impact && request_.solver.empty() && !SolverIsInstalled()) {
        return Out::Failure("CalculiX, which does the calculation, is not installed");
    }

    PartOnlyAtWelds(request_.study, request_.welds);
    if (BodiesOf(request_.study).size() != request_.others.size() + 1) {
        return Out::Failure("One of the bodies of the study no longer exists");
    }

    if (auto early = MakeDeck()) {
        return std::move(*early);
    }

    Stage(RunStage::Solving);
    if (request_.study.kind == StudyKind::Impact) {
        auto found = FollowImpact({request_.study, deck_.value, parts_, request_.onTime, request_.cancel, request_.enough}, mesh_.value);
        if (!found) {
            return Out::Failure(found.error);
        }
        StudyResult result;
        result.study = given_.study;
        result.mesh = std::move(mesh_.value);
        result.steps = std::move(found.value.steps);
        result.impact = std::move(found.value.impact);
        result.parts = std::move(parts_);
        result.massKg = deck_.value.massKg;
        result.warnings = std::move(deck_.value.warnings);
        result.warnings.insert(result.warnings.end(), found.value.warnings.begin(), found.value.warnings.end());
        AddWarnings(result);
        result.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started_).count();
        return Out::Success(std::move(result));
    }
    if (const std::string problem = RunSolver(); !problem.empty() || Cancelled()) {
        return Out::Failure(problem); // Empty after a stop
    }

    return ReadResults();
}

void StudyRun::Stage(RunStage s) {
    if (request_.onStage) {
        request_.onStage(s);
    }
}

bool StudyRun::Cancelled() {
    return request_.cancel && request_.cancel->load();
}

std::optional<kernel::Result<StudyResult>> StudyRun::MakeDeck() {
    Stage(RunStage::Meshing);
    if (request_.study.leftOutHoles > 0.0) {
        if (auto reason = LeaveOutHoles(request_); !reason.empty()) {
            return Out::Failure(std::move(reason));
        }
    }
    mesh_ = MeshParts(request_, given_.study.kind == StudyKind::Fatigue, parts_);
    if (!mesh_) {
        return Out::Failure(mesh_.error);
    }
    if (Cancelled()) {
        return Out::Failure({});
    }
    if (request_.study.kind == StudyKind::Warping) {
        Stage(RunStage::Solving);
        auto warped = RunWarping(request_, std::move(mesh_.value));
        if (!warped) {
            return warped;
        }
        warped.value.study = given_.study;
        AddWarpingWarnings(warped.value);
        warped.value.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started_).count();
        return warped;
    }
    deck_ = BuildDeck(request_.study, mesh_.value, [this](std::string_view key) { return Lookup(key); }, parts_);
    if (!deck_) {
        return Out::Failure(deck_.error);
    }
    return std::nullopt;
}

int StudyRun::Lookup(std::string_view key) {
    const auto it = request_.faceIndices.find(std::string(key));
    if (it == request_.faceIndices.end() || it->second < 0) {
        return -1;
    }
    const auto body = BodyAndFace(request_.study, key).bodyId;
    const auto part = std::find_if(parts_.begin(), parts_.end(), [&body](const MeshPart& p) { return p.bodyId == body; });
    return part == parts_.end() ? -1 : it->second + static_cast<int>(part->faces.begin);
}

std::string StudyRun::RunSolver() {
    if (folder_.Path().empty()) {
        return "There is no folder for temporary files";
    }
    {
        std::ofstream file(folder_.Path() / (std::string(kJob) + ".inp"), std::ios::binary);
        file << deck_.value.text;
        file.close();
        if (!file) {
            return "The input for CalculiX could not be written. The disk may be full";
        }
        deck_.value.text.clear();
        deck_.value.text.shrink_to_fit();
    }
    solvers::CalculixJob job;
    job.jobName = kJob;
    job.workDir = folder_.Path();
    job.ccxExecutable = request_.solver;
    job.cancelToken = request_.cancel;
    if (request_.study.kind == StudyKind::Vibration || request_.study.kind == StudyKind::Buckling) {
        job.threads = 1; // CalculiX 2.21 now and then finds wrong shapes with more.
    }
    const auto run = solvers::SolverRunner::RunCalculix(job);
    if (run.cancelled) {
        return {};
    }
    if (run.logText.find("best solution and residuals") != std::string::npos) {
        return "The calculation did not settle on an answer. A part may tip over or slide away under the load. Larger elements, friction between the parts, or parts that are glued "
               "instead of touching often help";
    }
    if (const auto reason = ReasonIn(run.logText); !run.ok || !reason.empty()) {
        return "CalculiX could not solve the study. " + (reason.empty() ? run.error : reason);
    }
    return {};
}

kernel::Result<StudyResult> StudyRun::ReadResults() {
    Stage(RunStage::Reading);
    auto steps = ReadFrd(folder_.Path() / (std::string(kJob) + ".frd"), (deck_.value.printed ? deck_.value.printed->mesh : mesh_.value).nodes.size());
    if (!steps) {
        return Out::Failure(steps.error);
    }
    if (request_.study.kind == StudyKind::Stress) {
        // Only the states with all of the load count, and without it.
        const std::size_t wanted = ShowsUnloaded(request_.study) ? 2 : 1;
        if (steps.value.size() < wanted) {
            return Out::Failure("CalculiX stopped before all of the load was on the part");
        }
        steps.value.erase(steps.value.begin(), steps.value.end() - static_cast<std::ptrdiff_t>(wanted));
    }
    if (request_.study.kind == StudyKind::Buckling) {
        steps.value.erase(steps.value.begin()); // The state before buckling comes first.
        if (steps.value.empty()) {
            return Out::Failure("CalculiX found no way in which the part buckles");
        }
    }
    StudyResult result;
    result.study = given_.study;
    result.mesh = std::move(mesh_.value);
    result.steps = std::move(steps.value);
    result.parts = parts_; // `lookup` still needs them.
    result.warnings = std::move(deck_.value.warnings);
    if (deck_.value.printed) {
        FindPrintedStress(result, *deck_.value.printed);
        result.mesh = std::move(deck_.value.printed->mesh);
    }
    if (request_.study.kind == StudyKind::Stress || request_.study.kind == StudyKind::HeatStress) {
        const auto glue = AddForces(result, deck_.value);
        result.welds = CheckWelds(result, request_.welds, glue);
        result.appliedForce = deck_.value.totalForce;
        AddContactAnswers(result, deck_.value);
        AddBoltForces(result, deck_.value);
    }
    if (given_.study.kind == StudyKind::Fatigue) {
        auto fatigue = FindFatigue(result);
        if (!fatigue) {
            return Out::Failure(fatigue.error);
        }
        result.fatigue = std::move(fatigue.value);
        AddWeldLives(result, request_.welds);
    }
    result.massKg = deck_.value.massKg;
    result.spots = TemperaturesOfSpots(result, request_.study, [this](std::string_view key) { return Lookup(key); });
    AddWarnings(result);
    if (request_.study.printing.on && !deck_.value.printed) {
        result.warnings.push_back("Studies with heat take the printed part as solid plastic");
    }
    result.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started_).count();
    return Out::Success(std::move(result));
}

kernel::Result<StudyResult> Solve(const RunRequest& given) {
    return StudyRun(given).Run();
}

} // namespace

kernel::Result<StudyResult> RunStudy(const RunRequest& given) {
    try {
        return Solve(given);
    } catch (const std::bad_alloc&) {
        return kernel::Result<StudyResult>::Failure("The calculation needs more memory than there is. Choose larger elements");
    }
}

} // namespace spark3d::simulation
