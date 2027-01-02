#include "spark3d/simulation/optimize_shape.hpp"

#include "cell_body.hpp"
#include "cell_solver.hpp"
#include "in_parallel.hpp"
#include "integrate.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/meshing/gmsh_mesher.hpp"
#include "spark3d/simulation/deck.hpp"
#include "vec.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <new>
#include <numeric>
#include <optional>
#include <utility>

namespace spark3d::simulation {

namespace {

// The method is the usual one, with a density between 0 and 1 for each cell. Half a density gives
// much less than half the stiffness, so cells end up full or empty.
constexpr double kEmpty = 1.0e-4;    // Stiffness of an empty cell, so that nothing is ever loose
constexpr double kMostChange = 0.2;  // Of a density in one round
constexpr int kFirstRounds = 18;     // In which half densities get weaker little by little
constexpr int kNextRounds = 12;      // The same for a shape that starts from another one
constexpr int kRoundsPerStep = 7;    // Then the border between full and empty gets sharper in steps
constexpr std::array kSharpness{1.0, 2.0, 4.0, 8.0, 16.0};
// A cell only carries when it is well above the density from which it counts as material. A thin rib then
// needs enough material around it, or it is no use.
constexpr double kCounts = 0.5;
constexpr double kCarries = 0.65;
constexpr double kReach = 1.5;       // Cells, at least, over which densities are mixed
constexpr std::size_t kMostTriangles = 40000;
constexpr double kMostPlaces = 1.0e8; // Cells in the box around the body, empty ones included. They all take memory.

/// Mixes the density of each cell with those around it. Nothing thinner than the reach survives that.
class Blur {
public:
    Blur(const CellBody& body, double reach) : body_(body) {
        const double cells = reach / body.size;
        const int reachCells = static_cast<int>(cells);
        for (int z = -reachCells; z <= reachCells; ++z) {
            for (int y = -reachCells; y <= reachCells; ++y) {
                for (int x = -reachCells; x <= reachCells; ++x) {
                    if (const double weight = cells - std::sqrt(static_cast<double>(x * x + y * y + z * z)); weight > 0.0) {
                        near_.push_back({{x, y, z}, weight});
                    }
                }
            }
        }
        total_.assign(body.cells.size(), 1.0);
        const auto sums = Sum(body.filled);
        total_ = sums;
    }
    [[nodiscard]] std::vector<double> Apply(std::vector<double> values) const {
        for (std::size_t i = 0; i < values.size(); ++i) {
            values[i] *= body_.filled[i];
        }
        auto out = Sum(values);
        for (std::size_t i = 0; i < out.size(); ++i) {
            out[i] /= total_[i];
        }
        return out;
    }
    /// From how a result changes with the mixed densities to how it changes with those before.
    [[nodiscard]] std::vector<double> Back(std::vector<double> slopes) const {
        for (std::size_t i = 0; i < slopes.size(); ++i) {
            slopes[i] /= total_[i];
        }
        auto out = Sum(slopes);
        for (std::size_t i = 0; i < out.size(); ++i) {
            out[i] *= body_.filled[i];
        }
        return out;
    }

private:
    struct Near {
        std::array<int, 3> step;
        double weight;
    };
    [[nodiscard]] std::vector<double> Sum(const std::vector<double>& values) const {
        std::vector<double> out(values.size());
        ForAll(values.size(), [&](std::size_t i) {
            const int place = body_.cells[i];
            const int x = place % body_.count[0];
            const int y = place / body_.count[0] % body_.count[1];
            const int z = place / body_.count[0] / body_.count[1];
            double sum = 0.0;
            for (const auto& neighbor : near_) {
                if (const int other = body_.CellAt(x + neighbor.step[0], y + neighbor.step[1], z + neighbor.step[2]); other >= 0) {
                    sum += neighbor.weight * values[static_cast<std::size_t>(other)];
                }
            }
            out[i] = sum;
        });
        return out;
    }
    const CellBody& body_;
    std::vector<Near> near_;
    std::vector<double> total_;
};

/// Pushes densities below the middle towards 0 and the others towards 1.
double Sharp(double density, double sharpness, double middle) {
    const double low = std::tanh(sharpness * middle);
    return (low + std::tanh(sharpness * (density - middle))) / (low + std::tanh(sharpness * (1.0 - middle)));
}
double SharpSlope(double density, double sharpness, double middle) {
    const double t = std::tanh(sharpness * (density - middle));
    return sharpness * (1.0 - t * t) / (std::tanh(sharpness * middle) + std::tanh(sharpness * (1.0 - middle)));
}

double SafetyOf(const std::vector<double>& stress, const std::vector<double>& used, double strength) {
    if (!(strength > 0.0)) {
        return 0.0;
    }
    std::vector<double> loaded;
    for (std::size_t i = 0; i < stress.size(); ++i) {
        if (used[i] > 0.0) {
            loaded.push_back(stress[i]);
        }
    }
    if (loaded.empty()) {
        return 0.0;
    }
    const auto place = loaded.begin() + static_cast<std::ptrdiff_t>(0.995 * static_cast<double>(loaded.size() - 1));
    std::nth_element(loaded.begin(), place, loaded.end());
    return *place > 0.0 ? std::min(kMaxSafety, strength / *place) : kMaxSafety;
}

class Optimizer {
public:
    Optimizer(const ShapeOptions& options, const CellBody& body, CellSolver& solver, std::vector<bool> kept, double reach, const std::atomic<bool>* cancel)
        : options_(options), body_(body), solver_(solver), kept_(std::move(kept)), cancel_(cancel), blur_(body, reach), smooth_(body, 2.0 * body.size) {
        volume_ = std::accumulate(body.filled.begin(), body.filled.end(), 0.0);
        for (std::size_t i = 0; i < kept_.size(); ++i) {
            keptVolume_ += kept_[i] ? body.filled[i] : 0.0;
        }
        for (std::size_t axis = 0; axis < 3; ++axis) {
            if (options.mirrored[axis]) {
                mirrors_.push_back(Mirror(axis));
            }
        }
        if (options.through >= 0 && options.through < 3) {
            const auto along = static_cast<std::size_t>(options.through);
            std::map<int, std::vector<int>> rows; // By their place in the grid at its start
            const std::array steps{1, body.count[0], body.count[0] * body.count[1]};
            for (std::size_t c = 0; c < body.cells.size(); ++c) {
                const int place = body.cells[c];
                rows[place - place / steps[along] % body.count[along] * steps[along]].push_back(static_cast<int>(c));
            }
            for (auto& [start, cells] : rows) {
                rows_.push_back(std::move(cells));
            }
        }
    }

    [[nodiscard]] double KeptShare() const { return keptVolume_ / volume_; }

    /// Finds the densities for a share of the material. False when it was cancelled or could not be solved.
    [[nodiscard]] bool Run(double share, std::size_t number) {
        const bool first = density_.empty();
        if (first) {
            density_.assign(body_.cells.size(), share);
            Keep(density_);
        }
        const int start = first ? kFirstRounds : kNextRounds;
        const double before = first ? share : last_;
        last_ = share;
        const int rounds = start + kRoundsPerStep * static_cast<int>(kSharpness.size());
        for (int round = 0; round < rounds; ++round) {
            if (options_.onProgress) {
                options_.onProgress(number, static_cast<double>(round) / rounds);
            }
            const double power = first ? std::min(3.0, 1.0 + 2.5 * round / kFirstRounds) : 3.0;
            const double sharpness = kSharpness[static_cast<std::size_t>(std::max(0, round - start) / kRoundsPerStep)];
            const auto mixed = blur_.Apply(density_);
            std::vector<double> stiffness(mixed.size());
            for (std::size_t i = 0; i < mixed.size(); ++i) {
                const double full = kept_[i] ? 1.0 : Sharp(mixed[i], sharpness, kCarries);
                stiffness[i] = body_.filled[i] * (kEmpty + (1.0 - kEmpty) * std::pow(full, power));
            }
            if (!solver_.Solve(stiffness, 1.0e-3, cancel_)) {
                return false;
            }
            auto gain = solver_.CellWork(); // How much stiffer the part gets with more material
            std::vector<double> cost(gain.size());
            for (std::size_t i = 0; i < gain.size(); ++i) {
                gain[i] *= body_.filled[i] * power * (kept_[i] ? 0.0 : std::pow(Sharp(mixed[i], sharpness, kCarries), power - 1.0) * SharpSlope(mixed[i], sharpness, kCarries));
                cost[i] = body_.filled[i] * (kept_[i] ? 0.0 : SharpSlope(mixed[i], sharpness, kCounts));
            }
            gain = blur_.Back(std::move(gain));
            cost = blur_.Back(std::move(cost));
            for (const auto& mirror : mirrors_) {
                Share(gain, mirror);
                Share(cost, mirror);
            }
            for (const auto& row : rows_) { // All cells of a row change together.
                for (auto* values : {&gain, &cost}) {
                    double sum = 0.0;
                    for (const int cell : row) {
                        sum += (*values)[static_cast<std::size_t>(cell)];
                    }
                    for (const int cell : row) {
                        (*values)[static_cast<std::size_t>(cell)] = sum;
                    }
                }
            }
            // From one shape to the next, the material goes little by little, so that ribs can move instead of breaking.
            Update(gain, cost, before + (share - before) * std::min(1.0, (round + 1.0) / start), sharpness);
        }
        return true;
    }

    /// Cuts the smoothed densities at kCounts. The cells that stay have 1.
    std::vector<double> Cut() {
        mixed_ = blur_.Apply(density_);
        core_.assign(mixed_.size(), false);
        for (std::size_t c = 0; c < mixed_.size(); ++c) {
            core_[c] = kept_[c] || mixed_[c] >= kCarries;
            mixed_[c] = kept_[c] ? 1.0 : Sharp(mixed_[c], kSharpness.back(), kCounts);
        }
        mixed_ = smooth_.Apply(std::move(mixed_)); // Leaves no steps from cell to cell
        std::vector<double> stays(mixed_.size());
        for (std::size_t c = 0; c < stays.size(); ++c) {
            stays[c] = core_[c] || mixed_[c] >= kCounts ? 1.0 : 0.0;
            // Where a rib is so thin that smoothing would break it
            mixed_[c] = core_[c] ? std::max(mixed_[c], kCounts + 0.05) : mixed_[c];
        }
        return stays;
    }
    [[nodiscard]] const std::vector<double>& Mixed() const { return mixed_; }

private:
    [[nodiscard]] std::vector<int> Mirror(std::size_t axis) const {
        std::vector<int> out;
        for (const int place : body_.cells) {
            std::array<int, 3> at{place % body_.count[0], place / body_.count[0] % body_.count[1], place / body_.count[0] / body_.count[1]};
            at[axis] = body_.count[axis] - 1 - at[axis];
            out.push_back(body_.CellAt(at[0], at[1], at[2]));
        }
        return out;
    }
    static void Share(std::vector<double>& values, const std::vector<int>& mirror) {
        const auto before = values;
        for (std::size_t i = 0; i < values.size(); ++i) {
            values[i] = mirror[i] >= 0 ? 0.5 * (before[i] + before[static_cast<std::size_t>(mirror[i])]) : before[i];
        }
    }
    void Keep(std::vector<double>& density) const {
        for (std::size_t i = 0; i < density.size(); ++i) {
            density[i] = kept_[i] ? 1.0 : density[i];
        }
    }
    /// Moves material to where it gains the most for its volume.
    void Update(const std::vector<double>& gain, const std::vector<double>& cost, double share, double sharpness) {
        std::vector<double> next(density_.size());
        const auto tryPrice = [&](double price) {
            for (std::size_t i = 0; i < next.size(); ++i) {
                const double worth = cost[i] > 0.0 ? std::sqrt(std::max(0.0, gain[i]) / (price * cost[i])) : 1.0;
                next[i] = std::clamp(density_[i] * worth, std::max(0.001, density_[i] - kMostChange), std::min(1.0, density_[i] + kMostChange));
            }
            Keep(next);
            const auto mixed = blur_.Apply(next);
            double sum = 0.0;
            for (std::size_t i = 0; i < mixed.size(); ++i) {
                sum += body_.filled[i] * (kept_[i] ? 1.0 : Sharp(mixed[i], sharpness, kCounts));
            }
            return sum / volume_;
        };
        double most = 0.0;
        for (std::size_t i = 0; i < gain.size(); ++i) {
            most = std::max(most, cost[i] > 0.0 ? gain[i] / cost[i] : 0.0);
        }
        if (!(most > 0.0)) {
            return;
        }
        double low = std::log(most) - 40.0;
        double high = std::log(most) + 5.0;
        for (int i = 0; i < 26; ++i) {
            const double middle = 0.5 * (low + high);
            (tryPrice(std::exp(middle)) > share ? low : high) = middle;
        }
        tryPrice(std::exp(high));
        density_ = std::move(next);
    }

    const ShapeOptions& options_;
    const CellBody& body_;
    CellSolver& solver_;
    std::vector<bool> kept_;
    const std::atomic<bool>* cancel_;
    Blur blur_;
    Blur smooth_;
    double volume_ = 0.0;
    double keptVolume_ = 0.0;
    double last_ = 0.0; // The share of the shape before
    std::vector<std::vector<int>> mirrors_;
    std::vector<std::vector<int>> rows_;
    std::vector<double> density_;
    std::vector<double> mixed_;
    std::vector<bool> core_; // Cells that carry
};

/// Sets loose cells to 0. False when the seeds are not all connected.
bool DropLoose(const CellBody& body, std::vector<double>& stays, const std::vector<int>& seeds) {
    std::vector<bool> reached(stays.size(), false);
    std::vector<int> open;
    const auto visit = [&](int cell) {
        if (cell >= 0 && stays[static_cast<std::size_t>(cell)] > 0.0 && !reached[static_cast<std::size_t>(cell)]) {
            reached[static_cast<std::size_t>(cell)] = true;
            open.push_back(cell);
        }
    };
    visit(seeds.front());
    while (!open.empty()) {
        const int place = body.cells[static_cast<std::size_t>(open.back())];
        open.pop_back();
        const int x = place % body.count[0];
        const int y = place / body.count[0] % body.count[1];
        const int z = place / body.count[0] / body.count[1];
        for (const int step : {-1, 1}) {
            visit(body.CellAt(x + step, y, z));
            visit(body.CellAt(x, y + step, z));
            visit(body.CellAt(x, y, z + step));
        }
    }
    for (std::size_t i = 0; i < stays.size(); ++i) {
        stays[i] = reached[i] ? stays[i] : 0.0;
    }
    return std::all_of(seeds.begin(), seeds.end(), [&reached](int cell) { return reached[static_cast<std::size_t>(cell)]; });
}

std::string Percent(double share) { return std::to_string(static_cast<int>(std::lround(100.0 * share))) + " %"; }

} // namespace

namespace {

/// Finds lighter shapes of a part
class ShapeSearch {
public:
    ShapeSearch(const RunRequest& request, const ShapeOptions& options) : request_(request), options_(options) {}

    kernel::Result<LighterShapes> Run();

private:
    using Out = kernel::Result<LighterShapes>;

    bool Cancelled();
    /// The weight of the part would change with its shape, and it is small next to most loads.
    static bool OnWholeBody(const Load& load);
    std::string PrepareMesh();
    int Lookup(std::string_view key);
    std::string FindSeeds();
    bool Keep(const std::string& key);
    std::string SolveWhole();
    kernel::Result<LighterShapes> RemoveCells();

    const RunRequest& request_;
    const ShapeOptions& options_;
    Study study_;
    LighterShapes out_;
    kernel::Result<double> volume_;
    double size_ = 0.0;
    kernel::Result<meshing::VolumeMesh> mesh_;
    kernel::Result<Deck> deck_;
    CellBody body_;
    std::optional<CellSolver> solver_;
    const std::vector<kernel::Vec3>* nodes_ = nullptr;
    std::vector<bool> kept_;
    std::vector<int> seeds_; // Every one of these faces has to stay connected
    double before_ = 0.0;
    double strength_ = 0.0;
    std::optional<Optimizer> optimizer_;
};

kernel::Result<LighterShapes> ShapeSearch::Run() {
    study_ = request_.study;
    if (study_.kind != StudyKind::Stress) {
        return Out::Failure("Only a stress study can lead to a lighter shape");
    }
    if (!study_.others.empty()) {
        return Out::Failure("Lighter shapes need a study of one body. Choose the body in Edit Study");
    }
    if (auto missing = MissingInput(study_); !missing.empty()) {
        return Out::Failure(std::move(missing));
    }
    if (std::erase_if(study_.loads, [&](const Load& load) { return OnWholeBody(load) || load.kind == LoadKind::Spin; }) > 0) {
        out_.warnings.push_back("Weight, spinning and warming of the part are left out");
    }
    if (std::none_of(study_.loads.begin(), study_.loads.end(), [](const Load& load) { return Accepts(StudyKind::Stress, load.kind); })) {
        return Out::Failure("Add a force, a pressure or a moment on a face. The weight of the part alone is not enough");
    }
    for (auto& support : study_.supports) {
        for (const auto& distance : support.displacement) {
            if (support.kind == SupportKind::Displacement && distance.value_or(0.0) != 0.0) {
                return Out::Failure("\"" + support.name + "\" moves the part. Lighter shapes need supports that stay where they are");
            }
        }
    }
    study_.printing.on = false;
    study_.largeMovement = false;
    study_.yields = false;

    if (const std::string problem = PrepareMesh(); !problem.empty() || Cancelled()) {
        return Out::Failure(problem); // Empty after a stop
    }

    if (const std::string problem = FindSeeds(); !problem.empty()) {
        return Out::Failure(problem);
    }

    if (const std::string problem = SolveWhole(); !problem.empty() || Cancelled()) {
        return Out::Failure(problem); // Empty after a stop
    }

    const double reach = std::max(kReach * size_, 0.5 * options_.thinnest);
    if (options_.thinnest > 0.0 && options_.thinnest < 1.9 * kReach * size_) {
        out_.warnings.push_back("Ribs come out about " + NumberText(2.0 * kReach * size_) + " mm thick or more. A finer detail allows thinner ones");
    }
    optimizer_.emplace(options_, body_, (*solver_), kept_, reach, request_.cancel);
    return RemoveCells();
}

bool ShapeSearch::Cancelled() {
    return request_.cancel != nullptr && request_.cancel->load();
}

bool ShapeSearch::OnWholeBody(const Load& load) {
    return Accepts(StudyKind::Stress, load.kind) && !NeedsFaces(load.kind);
}

std::string ShapeSearch::PrepareMesh() {
    volume_ = kernel::KernelAdapter::ComputeVolume(request_.shape);
    if (!volume_ || !(std::abs(volume_.value) > 0.0)) {
        return "The body has no volume";
    }
    double area = 0.0;
    for (const auto& face : kernel::KernelAdapter::EnumerateFaces(request_.shape)) {
        area += face.area;
    }
    // A plate needs two cells through its thickness.
    const double thickness = 2.0 * std::abs(volume_.value) / area;
    size_ = std::cbrt(std::abs(volume_.value) / std::clamp(options_.cells, 1000, 400000));
    if (size_ > 0.5 * thickness) {
        size_ = 0.5 * thickness;
        if (std::abs(volume_.value) / (size_ * size_ * size_) > std::max(200000.0, 2.0 * options_.cells)) {
            return "The body is too thin for its size. Lighter shapes need a solid block to cut from";
        }
    }
    const auto box = kernel::KernelAdapter::ComputeBoundingBox(request_.shape);
    if (!box) {
        return box.error;
    }
    const Vec3 span = Times(Minus(box.value.max, box.value.min), 1.0 / size_);
    if (!((span.x + 3.0) * (span.y + 3.0) * (span.z + 3.0) < kMostPlaces)) {
        return "The body is too thin for the space that it takes up. Lighter shapes need a solid block to cut from";
    }
    out_.cell = size_;
    meshing::VolumeMeshOptions meshOptions;
    const double usual = study_.elementSize > 0.0 ? study_.elementSize : AutomaticElementSize(request_.shape);
    meshOptions.size = std::min(usual, 2.0 * size_);
    mesh_ = meshing::GmshMesher::MeshSolid(request_.shape, meshOptions);
    if (!mesh_) {
        return mesh_.error;
    }
    if (Cancelled()) {
        return {};
    }
    deck_ = BuildDeck(study_, mesh_.value, [this](std::string_view key) { return Lookup(key); });
    if (!deck_) {
        return deck_.error;
    }
    return {};
}

int ShapeSearch::Lookup(std::string_view key) {
    const auto it = request_.faceIndices.find(std::string(key));
    return it == request_.faceIndices.end() ? -1 : it->second;
}

std::string ShapeSearch::FindSeeds() {
    body_ = DivideIntoCells(mesh_.value, size_);
    if (body_.cells.empty()) {
        return "The body could not be divided into small cubes";
    }
    solver_.emplace(body_.count, size_, body_.cells, study_.material.youngMPa, study_.material.poisson);
    nodes_ = &mesh_.value.nodes;
    for (std::size_t n = 0; n < nodes_->size(); ++n) {
        if (const Vec3& force = deck_.value.nodeLoads[n]; Length(force) > 0.0) {
            solver_->AddLoad(Minus((*nodes_)[n], body_.corner), force);
        }
    }
    for (const auto& held : deck_.value.held) {
        for (const auto& direction : held.directions) {
            solver_->Hold(Minus((*nodes_)[static_cast<std::size_t>(held.node)], body_.corner), direction);
        }
    }

    // Faces that something touches stay, with a little material behind them.
    kept_ = std::vector<bool>(body_.cells.size(), false);
    bool found = true;
    for (const auto& support : study_.supports) {
        for (const auto& key : Accepts(StudyKind::Stress, support.kind) ? support.faceIds : std::vector<std::string>{}) {
            found = Keep(key) && found;
        }
    }
    for (const auto& load : study_.loads) {
        for (const auto& key : Accepts(StudyKind::Stress, load.kind) ? load.faceIds : std::vector<std::string>{}) {
            found = Keep(key) && found;
        }
    }
    for (const auto& key : options_.keptFaces) {
        found = Keep(key) && found;
    }
    if (!found || seeds_.empty()) {
        return "A face of the study no longer exists";
    }
    return {};
}

bool ShapeSearch::Keep(const std::string& key) {
    const int face = Lookup(key);
    if (face < 0 || face >= static_cast<int>(mesh_.value.faces.size())) {
        return false;
    }
    bool isFirst = true;
    for (const auto& t : mesh_.value.faces[static_cast<std::size_t>(face)].triangles) {
        const Vec3& a = (*nodes_)[static_cast<std::size_t>(t[0])];
        const double edge =
            std::max({Length(Minus((*nodes_)[static_cast<std::size_t>(t[1])], a)),
                      Length(Minus((*nodes_)[static_cast<std::size_t>(t[2])], a)),
                      Length(Minus((*nodes_)[static_cast<std::size_t>(t[2])], (*nodes_)[static_cast<std::size_t>(t[1])]))});
        const int parts = std::clamp(static_cast<int>(std::ceil(2.0 * edge / size_)), 1, 200);
        for (int i = 0; i <= parts; ++i) {
            for (int j = 0; i + j <= parts; ++j) {
                const double u = static_cast<double>(i) / parts;
                const double v = static_cast<double>(j) / parts;
                const auto p = PointIn(mesh_.value, t, {1.0 - u - v, u, v}, 1.0);
                for (const double deep : {0.3, 1.2}) {
                    if (const int cell = solver_->CellAt(Minus(Minus(p.at, Times(p.normal, deep * size_)), body_.corner)); cell >= 0) {
                        kept_[static_cast<std::size_t>(cell)] = true;
                        if (isFirst) {
                            seeds_.push_back(cell);
                            isFirst = false;
                        }
                    }
                }
            }
        }
    }
    return true;
}

std::string ShapeSearch::SolveWhole() {
    if (!solver_->Solve(body_.filled, 1.0e-4, request_.cancel)) {
        return Cancelled() ? "" : "The part could not be calculated. Check its supports";
    }
    before_ = solver_->Work();
    if (!(before_ > 0.0)) {
        return "The loads do not bend the part, so there is nothing to compare shapes by";
    }
    strength_ = study_.material.yieldMPa;
    out_.massBefore = std::abs(volume_.value) * study_.material.densityKgM3 * 1.0e-9;
    out_.safetyBefore = SafetyOf(solver_->CellStress(), body_.filled, strength_);
    return {};
}

kernel::Result<LighterShapes> ShapeSearch::RemoveCells() {
    // From the heaviest to the lightest, because each one starts from the one before.
    std::vector<std::size_t> order(options_.shares.size());
    std::iota(order.begin(), order.end(), std::size_t{0});
    std::sort(order.begin(), order.end(), [this](std::size_t a, std::size_t b) { return options_.shares[a] > options_.shares[b]; });
    std::vector<LighterShape> shapes(order.size());
    std::string reason;
    for (std::size_t i = 0; i < order.size(); ++i) {
        const double share = std::clamp(options_.shares[order[i]], 0.05, 0.95);
        if (optimizer_->KeptShare() > 0.8 * share) {
            reason = "The faces with supports and loads take " + Percent(optimizer_->KeptShare()) + " of the material, so " +
                     Percent(share) + " is not possible";
            break;
        }
        if (!optimizer_->Run(share, i)) {
            return Out::Failure(Cancelled() ? "" : "The calculation of the shape found no answer");
        }
        auto stays = optimizer_->Cut();
        if (!DropLoose(body_, stays, seeds_)) {
            reason = "With " + Percent(share) + " of the material, the ribs do not connect all faces. Use more material or a finer detail";
            break;
        }
        auto values = optimizer_->Mixed();
        std::vector<double> stiffness(stays.size());
        for (std::size_t c = 0; c < stays.size(); ++c) {
            values[c] = stays[c] == 0.0 && values[c] >= kCounts ? 0.0 : values[c];
            stiffness[c] = stays[c] * body_.filled[c];
        }
        if (!solver_->Solve(stiffness, 1.0e-4, request_.cancel)) {
            return Out::Failure(Cancelled() ? "" : "The calculation of the shape found no answer");
        }
        LighterShape& shape = shapes[order[i]];
        shape.share = share;
        shape.stiffness = before_ / solver_->Work();
        shape.safety = SafetyOf(solver_->CellStress(), stiffness, strength_);
        double cut = 0.0;
        shape.surface = LargestPiece(SurfaceAbove(body_, values, kCounts, 2.0 * size_), cut, shape.hollow);
        shape.massKg = cut * study_.material.densityKgM3 * 1.0e-9;
        if (shape.surface.corners.size() > kMostTriangles) {
            shape.surface = kernel::SimplifyMesh(shape.surface, kMostTriangles);
        }
        if (options_.onProgress) {
            options_.onProgress(i, 1.0);
        }
    }
    for (auto& shape : shapes) {
        if (!shape.surface.corners.empty()) {
            out_.shapes.push_back(std::move(shape));
        }
    }
    if (out_.shapes.empty()) {
        return Out::Failure(reason.empty() ? "No share of the material was chosen" : reason);
    }
    if (!reason.empty()) {
        out_.warnings.push_back(reason);
    }
    return Out::Success(std::move(out_));
}

kernel::Result<LighterShapes> FindShapes(const RunRequest& request, const ShapeOptions& options) {
    return ShapeSearch(request, options).Run();
}

} // namespace

kernel::Result<LighterShapes> OptimizeShape(const RunRequest& request, const ShapeOptions& options) {
    try {
        return FindShapes(request, options);
    } catch (const std::bad_alloc&) {
        return kernel::Result<LighterShapes>::Failure("The calculation needs more memory than there is. Choose a coarser detail");
    }
}

} // namespace spark3d::simulation
