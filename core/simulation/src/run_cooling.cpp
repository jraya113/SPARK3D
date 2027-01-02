#include "spark3d/simulation/run_study.hpp"

#include "air_solver.hpp"
#include "cooling_grid.hpp"
#include "spark3d/constants/physical_constants.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "vec.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <limits>
#include <map>
#include <numbers>
#include <optional>
#include <utility>
#include <vector>

namespace spark3d::simulation {

namespace {

constexpr double kZero = constants::kZeroCelsius;
constexpr double kPerHour = 1.0 / 3600.0;
// Above these Reynolds numbers the air has eddies. The parts on a board stir the air earlier than a smooth plate.
constexpr double kTurbulentWind = 50000.0;
constexpr double kTurbulentFan = 2300.0;

std::size_t MainAxis(const Vec3& direction) {
    const auto v = Values(direction);
    return static_cast<std::size_t>(std::ranges::max_element(v, {}, [](double x) { return std::abs(x); }) - v.begin());
}

/// The boxes of the grid with their size and place.
class Boxes {
public:
    explicit Boxes(const AirGrid& grid) : grid_(grid) {}
    [[nodiscard]] std::array<std::size_t, 3> PlaceOf(std::size_t cell) const {
        const std::size_t x = std::max<std::size_t>(grid_.Count(0), 1);
        const std::size_t y = std::max<std::size_t>(grid_.Count(1), 1);
        return {cell % x, cell / x % y, cell / (x * y)};
    }
    [[nodiscard]] double Wide(std::size_t axis, std::size_t i) const { return grid_.lines[axis][i + 1] - grid_.lines[axis][i]; } // m
    [[nodiscard]] double Middle(std::size_t axis, std::size_t i) const { return 500.0 * (grid_.lines[axis][i + 1] + grid_.lines[axis][i]); } // mm
    [[nodiscard]] double Volume(std::size_t cell) const {
        const auto p = PlaceOf(cell);
        return Wide(0, p[0]) * Wide(1, p[1]) * Wide(2, p[2]);
    }
    /// From a place in mm to the box. 0 inside it.
    [[nodiscard]] double Distance(std::size_t cell, const Vec3& to) const {
        const auto p = PlaceOf(cell);
        const auto at = Values(to);
        double square = 0.0;
        for (std::size_t a = 0; a < 3; ++a) {
            const double away = std::max(0.0, std::abs(at[a] - Middle(a, p[a])) - 500.0 * Wide(a, p[a]));
            square += away * away;
        }
        return std::sqrt(square);
    }

private:
    const AirGrid& grid_;
};

/// The boxes of a part that lie below a round spot on its surface.
std::vector<std::size_t> UnderSpot(const Boxes& boxes, const std::vector<std::size_t>& cells, const Load& spot, const Vec3& normal) {
    std::vector<std::size_t> out;
    const std::size_t axis = MainAxis(normal);
    const auto middle = Values(spot.at);
    const double inside = Values(normal)[axis] > 0.0 ? -1.0 : 1.0; // Into the part
    for (const auto cell : cells) {
        const auto p = boxes.PlaceOf(cell);
        double radius = 0.0;
        for (std::size_t a = 0; a < 3; ++a) {
            radius = a == axis ? radius : std::hypot(radius, boxes.Middle(a, p[a]) - middle[a]);
        }
        const double depth = inside * (boxes.Middle(axis, p[axis]) - middle[axis]);
        if (radius <= 0.5 * spot.diameter && depth > 0.0 && depth <= 500.1 * boxes.Wide(axis, p[axis]) + 1.0e-6) {
            out.push_back(cell);
        }
    }
    if (out.empty() && !cells.empty()) { // Smaller than a box
        out.push_back(*std::ranges::min_element(cells, {}, [&](std::size_t cell) { return boxes.Distance(cell, spot.at); }));
    }
    return out;
}

/// Lets a fan move the air through the sides of boxes. False when there is no air at its place.
bool AddFan(AirProblem& problem, const Boxes& boxes, const Load& fan) {
    const std::size_t axis = MainAxis(fan.direction);
    const auto at = Values(fan.at);
    const auto& lines = problem.grid.lines[axis];
    const auto plane = static_cast<std::size_t>(std::ranges::min_element(lines, {}, [&](double x) { return std::abs(1000.0 * x - at[axis]); }) - lines.begin());
    if (plane == 0 || plane + 1 == lines.size()) {
        return false;
    }
    const std::size_t u = (axis + 1) % 3;
    const std::size_t v = (axis + 2) % 3;
    std::vector<AirDrive> sides;
    double area = 0.0;
    for (std::size_t j = 0; j < problem.grid.Count(v); ++j) {
        for (std::size_t i = 0; i < problem.grid.Count(u); ++i) {
            if (std::hypot(boxes.Middle(u, i) - at[u], boxes.Middle(v, j) - at[v]) > 0.5 * fan.diameter) {
                continue;
            }
            std::array<std::size_t, 3> cell{};
            cell[axis] = plane;
            cell[u] = i;
            cell[v] = j;
            auto before = cell;
            --before[axis];
            if (problem.grid.solid[problem.grid.At(cell[0], cell[1], cell[2])] < 0 && problem.grid.solid[problem.grid.At(before[0], before[1], before[2])] < 0) {
                sides.push_back({axis, cell, 0.0});
                area += boxes.Wide(u, i) * boxes.Wide(v, j);
            }
        }
    }
    const double speed = area > 0.0 ? fan.magnitude * kPerHour / area * (Values(fan.direction)[axis] < 0.0 ? -1.0 : 1.0) : 0.0;
    for (auto& side : sides) {
        side.speed = speed;
        problem.drives.push_back(side);
    }
    return !sides.empty();
}

/// The temperature of a part at its surface, from the boxes around that place.
class Temperatures {
public:
    Temperatures(const AirField& air, const std::vector<std::vector<std::size_t>>& cells) : air_(air), cells_(cells) {}

    [[nodiscard]] double At(int part, const Vec3& p) const {
        const auto at = Values(p);
        std::array<std::array<std::size_t, 2>, 3> box{};
        std::array<double, 3> share{};
        for (std::size_t a = 0; a < 3; ++a) {
            const auto& lines = air_.lines[a];
            std::size_t low = 0; // The last middle before the place
            while (low + 2 < air_.Count(a) && 0.5 * (lines[low + 1] + lines[low + 2]) <= at[a]) {
                ++low;
            }
            const double from = 0.5 * (lines[low] + lines[low + 1]);
            const double to = 0.5 * (lines[low + 1] + lines[low + 2]);
            box[a] = {low, low + 1};
            share[a] = std::clamp((at[a] - from) / (to - from), 0.0, 1.0);
        }
        double sum = 0.0;
        double weights = 0.0;
        for (std::size_t n = 0; n < 8; ++n) {
            const std::array<std::size_t, 3> high{n & 1U, n >> 1U & 1U, n >> 2U};
            const std::size_t cell = air_.At(box[0][high[0]], box[1][high[1]], box[2][high[2]]);
            if (air_.part[cell] == part) {
                double weight = 1.0e-9;
                double product = 1.0;
                for (std::size_t a = 0; a < 3; ++a) {
                    product *= high[a] == 1 ? share[a] : 1.0 - share[a];
                }
                weight += product;
                sum += weight * air_.temperature[cell];
                weights += weight;
            }
        }
        if (weights > 0.0) {
            return sum / weights;
        }
        // A thin place that no box fills
        double nearest = std::numeric_limits<double>::max();
        double found = 0.0;
        for (const auto cell : cells_[static_cast<std::size_t>(part)]) {
            const auto place = air_.PlaceOf(cell);
            double square = 0.0;
            for (std::size_t a = 0; a < 3; ++a) {
                const double away = 0.5 * (air_.lines[a][place[a]] + air_.lines[a][place[a] + 1]) - at[a];
                square += away * away;
            }
            if (square < nearest) {
                nearest = square;
                found = air_.temperature[cell];
            }
        }
        return found;
    }

private:
    const AirField& air_;
    const std::vector<std::vector<std::size_t>>& cells_;
};

/// The surface of a part with triangles that are small enough to show the temperatures.
void AddSurface(meshing::VolumeMesh& mesh, const kernel::Triangles& surface, double size) {
    std::map<std::pair<int, int>, int> halves; // The node in the middle of an edge
    const int first = static_cast<int>(mesh.nodes.size());
    mesh.nodes.insert(mesh.nodes.end(), surface.points.begin(), surface.points.end());
    const auto length = [&mesh](int a, int b) { return Length(Minus(mesh.nodes[static_cast<std::size_t>(a)], mesh.nodes[static_cast<std::size_t>(b)])); };
    const auto half = [&](int a, int b) {
        const auto [it, isNew] = halves.try_emplace(std::minmax(a, b), static_cast<int>(mesh.nodes.size()));
        if (isNew) {
            mesh.nodes.push_back(Times(Plus(mesh.nodes[static_cast<std::size_t>(a)], mesh.nodes[static_cast<std::size_t>(b)]), 0.5));
        }
        return it->second;
    };
    std::vector<std::array<int, 3>> open;
    for (const auto& t : surface.corners) {
        open.push_back({first + static_cast<int>(t[0]), first + static_cast<int>(t[1]), first + static_cast<int>(t[2])});
    }
    auto& face = mesh.faces.emplace_back();
    while (!open.empty()) {
        const auto t = open.back();
        open.pop_back();
        std::size_t longest = 0;
        for (std::size_t i = 1; i < 3; ++i) {
            longest = length(t[i], t[(i + 1) % 3]) > length(t[longest], t[(longest + 1) % 3]) ? i : longest;
        }
        const int a = t[longest];
        const int b = t[(longest + 1) % 3];
        const int c = t[(longest + 2) % 3];
        if (length(a, b) > size) {
            const int m = half(a, b);
            open.push_back({a, m, c});
            open.push_back({m, b, c});
            continue;
        }
        face.triangles.push_back({t[0], t[1], t[2], half(t[0], t[1]), half(t[1], t[2]), half(t[2], t[0])});
    }
    for (int n = first; n < static_cast<int>(mesh.nodes.size()); ++n) {
        face.nodes.push_back(n);
    }
}

} // namespace

namespace {

/// Runs a study of cooling by moving air
class CoolingRun {
public:
    explicit CoolingRun(const RunRequest& request) : request_(request) {}

    kernel::Result<StudyResult> Run();

private:
    using Out = kernel::Result<StudyResult>;

    struct Spot {
        int loadId = 0;
        std::vector<std::size_t> cells;
    };

    void Stage(RunStage s);
    std::string Name(std::size_t part);
    std::size_t PartOf(const std::string& id);
    void ReadConditions();
    std::string DivideSpace();
    std::string FillCells();
    std::string PlaceLoads();
    kernel::Result<StudyResult> ReadResults();

    const RunRequest& request_;
    std::chrono::steady_clock::time_point started_;
    const Study* study_ = nullptr;
    std::vector<std::string> bodies_;
    std::vector<kernel::Shape> shapes_;
    Vec3 wind_;
    CoolingGridOptions options_;
    std::size_t upAxis_ = 0;
    bool upward_ = false;
    double fanReynolds_ = 0.0;
    double kelvin_ = 0.0;
    double density_ = 0.0;
    double viscosity_ = 0.0;
    StudyResult result_;
    CoolingGrid made_;
    AirProblem problem_;
    std::optional<Boxes> boxes_;
    double size_ = 0.0; // mm, of all parts
    std::vector<std::vector<std::size_t>> cells_;
    CoolingResult cooling_;
    std::vector<Spot> spots_;
    AirSolution solved_;
};

kernel::Result<StudyResult> CoolingRun::Run() {
    started_ = std::chrono::steady_clock::now();
    study_ = &request_.study;
    if (auto missing = MissingInput((*study_)); !missing.empty()) {
        return Out::Failure(std::move(missing));
    }
    bodies_ = BodiesOf((*study_));
    if (request_.others.size() + 1 != bodies_.size()) {
        return Out::Failure("A body of the study has no shape");
    }
    Stage(RunStage::Meshing);
    shapes_ = std::vector<kernel::Shape>{request_.shape};
    shapes_.insert(shapes_.end(), request_.others.begin(), request_.others.end());

    ReadConditions();
    if (const std::string problem = DivideSpace(); !problem.empty()) {
        return Out::Failure(problem);
    }
    if (request_.cancel && request_.cancel->load()) {
        return Out::Failure({});
    }

    cells_ = std::vector<std::vector<std::size_t>>(bodies_.size());
    for (std::size_t cell = 0; cell < problem_.grid.solid.size(); ++cell) {
        if (const int part = problem_.grid.solid[cell]; part >= 0) {
            cells_[static_cast<std::size_t>(part)].push_back(cell);
        }
    }
    if (const std::string problem = FillCells(); !problem.empty()) {
        return Out::Failure(problem);
    }

    // Heat and fans
    problem_.heat.assign(problem_.grid.Cells(), 0.0);
    for (std::size_t p = 0; p < bodies_.size(); ++p) {
        cooling_.parts.push_back({bodies_[p], Name(p), 0.0, 0.0, 0.0});
    }
    if (const std::string problem = PlaceLoads(); !problem.empty()) {
        return Out::Failure(problem);
    }

    Stage(RunStage::Solving);
    solved_ = SolveAir(problem_);
    if (solved_.temperature.empty()) {
        return Out::Failure({}); // Cancelled
    }
    if (std::ranges::any_of(solved_.temperature, [](double t) { return !std::isfinite(t); })) {
        return Out::Failure("The calculation did not settle on an answer. Another cell size in Mesh Settings often helps");
    }

    return ReadResults();
}

void CoolingRun::Stage(RunStage s) {
    if (request_.onStage) {
        request_.onStage(s);
    }
}

std::string CoolingRun::Name(std::size_t part) {
    return part < request_.names.size() ? request_.names[part] : bodies_[part];
}

std::size_t CoolingRun::PartOf(const std::string& id) {
    return static_cast<std::size_t>(std::ranges::find(bodies_, id) - bodies_.begin());
}

void CoolingRun::ReadConditions() {
    // Room for the air that comes, leaves and rises
    options_.size = study_->elementSize;
    upAxis_ = MainAxis(study_->air.up);
    upward_ = Values(study_->air.up)[upAxis_] > 0.0;
    for (std::size_t a = 0; a < 3; ++a) {
        options_.margin[a] = {0.35, 0.35};
    }
    options_.margin[upAxis_] = upward_ ? std::array{0.35, 0.8} : std::array{0.8, 0.35};
    kelvin_ = study_->air.celsius + kZero;
    density_ = constants::kSeaLevelPressure / (constants::kRoundedDryAirGasConstant * kelvin_);
    viscosity_ = 1.716e-5 * std::pow(kelvin_ / kZero, 1.5) * (kZero + 110.4) / (kelvin_ + 110.4); // Sutherland's law
    for (const auto& load : study_->loads) {
        if (load.kind == LoadKind::Wind) {
            wind_ = Times(Unit(load.direction), load.magnitude);
            for (std::size_t a = 0; a < 3; ++a) {
                const double along = Values(Unit(wind_))[a];
                options_.margin[a][along > 0.0 ? 1 : 0] = std::max(options_.margin[a][along > 0.0 ? 1 : 0], std::abs(along));
                options_.margin[a][along > 0.0 ? 0 : 1] = std::max(options_.margin[a][along > 0.0 ? 0 : 1], 0.5 * std::abs(along));
            }
        } else if (load.kind == LoadKind::Fan) {
            const std::size_t axis = MainAxis(load.direction);
            const auto at = Values(load.at);
            for (std::size_t a = 0; a < 3; ++a) {
                if (a == axis) {
                    options_.planes[a].push_back(at[a]);
                } else {
                    options_.planes[a].push_back(at[a] - 0.5 * load.diameter);
                    options_.planes[a].push_back(at[a] + 0.5 * load.diameter);
                }
            }
            const double across = load.diameter * 1.0e-3;
            const double speed = std::abs(load.magnitude) * kPerHour / (0.25 * std::numbers::pi * across * across);
            fanReynolds_ = std::max(fanReynolds_, density_ * speed * across / viscosity_);
        }
    }
}

std::string CoolingRun::DivideSpace() {
    for (std::size_t p = 0; p < bodies_.size(); ++p) {
        const auto box = MaterialOf((*study_), p).acrossWmK > 0.0 ? kernel::KernelAdapter::ComputeBoundingBox(shapes_[p])
                                                                  : kernel::Result<kernel::BoundingBox>::Failure({});
        if (box) { // Heat that leaves a chip spreads in the upper layers of the board, which one box would not show.
            const std::array sizes{box.value.SizeX(), box.value.SizeY(), box.value.SizeZ()};
            const auto thin = static_cast<std::size_t>(std::ranges::min_element(sizes) - sizes.begin());
            for (const double part : {0.25, 0.5, 0.75}) {
                options_.planes.at(thin).push_back(Values(box.value.min)[thin] + part * sizes.at(thin));
            }
        }
    }
    auto divided = DivideForCooling(shapes_, options_);
    if (!divided) {
        return divided.error;
    }
    result_.study = (*study_);
    made_ = std::move(divided.value);
    problem_.grid = std::move(made_.grid);
    problem_.ambient = study_->air.celsius;
    problem_.density = density_;
    problem_.viscosity = viscosity_;
    problem_.conductivity = 0.0241 * std::pow(kelvin_ / kZero, 0.81);
    problem_.wind = wind_;
    problem_.gravity = Times(Vec3{upAxis_ == 0 ? 1.0 : 0.0, upAxis_ == 1 ? 1.0 : 0.0, upAxis_ == 2 ? 1.0 : 0.0},
                             upward_ ? -constants::kStandardGravity : constants::kStandardGravity);
    problem_.cancel = request_.cancel;
    problem_.onIteration = request_.onIteration;
    boxes_.emplace(problem_.grid);
    double along = 0.0;
    for (std::size_t a = 0; a < 3; ++a) {
        const double wide = made_.high[a] - made_.low[a];
        size_ = std::hypot(size_, wide);
        along += std::abs(Values(Unit(wind_))[a]) * wide;
        for (const bool high : {false, true}) {
            const double outward = (high ? 1.0 : -1.0) * Values(wind_)[a];
            problem_.sides[a][high ? 1 : 0] = outward < -0.05 * Length(wind_) ? AirSide::Inflow : AirSide::Open;
        }
    }
    problem_.turbulent = density_ * Length(wind_) * along * 1.0e-3 / viscosity_ > kTurbulentWind || fanReynolds_ > kTurbulentFan;
    return {};
}

std::string CoolingRun::FillCells() {
    for (std::size_t p = 0; p < bodies_.size(); ++p) {
        const Material& m = MaterialOf((*study_), p);
        AirSolid solid{{m.conductivityWmK, m.conductivityWmK, m.conductivityWmK}, study_->air.emissivity};
        const auto box = kernel::KernelAdapter::ComputeBoundingBox(shapes_[p]);
        if (!box) {
            return box.error;
        }
        if (m.acrossWmK > 0.0) {
            const std::array sizes{box.value.SizeX(), box.value.SizeY(), box.value.SizeZ()};
            solid.conductivity.at(static_cast<std::size_t>(std::ranges::min_element(sizes) - sizes.begin())) = m.acrossWmK;
        }
        problem_.materials.push_back(solid);
        if (cells_[p].empty()) { // Too small for a box: it is where the nearest part is.
            const Vec3 middle = Times(Plus(box.value.min, box.value.max), 0.5);
            double nearest = std::numeric_limits<double>::max();
            std::size_t found = 0;
            for (std::size_t cell = 0; cell < problem_.grid.solid.size(); ++cell) {
                if (problem_.grid.solid[cell] >= 0) {
                    if (const double away = boxes_->Distance(cell, middle); away < nearest) {
                        nearest = away;
                        found = cell;
                    }
                }
            }
            if (nearest == std::numeric_limits<double>::max()) {
                return "The parts are too small for the cells. Choose a smaller size in Mesh Settings";
            }
            cells_[p] = {found};
        }
    }
    return {};
}

std::string CoolingRun::PlaceLoads() {
    for (const auto& load : study_->loads) {
        if (load.kind == LoadKind::Fan) {
            if (load.magnitude != 0.0 && !AddFan(problem_, (*boxes_), load)) {
                return "There is no free air at the place of \"" + load.name + "\", or its diameter is too small. Move the fan";
            }
        } else if (load.kind == LoadKind::HeatSource) {
            std::vector<std::size_t> heated;
            double volume = 0.0;
            for (std::size_t p = 0; p < bodies_.size(); ++p) {
                if (load.bodyId.empty() || p == PartOf(load.bodyId)) {
                    heated.insert(heated.end(), cells_[p].begin(), cells_[p].end());
                }
            }
            for (const auto cell : heated) {
                volume += boxes_->Volume(cell);
            }
            for (std::size_t p = 0; p < bodies_.size(); ++p) {
                if (load.bodyId.empty() || p == PartOf(load.bodyId)) {
                    for (const auto cell : cells_[p]) {
                        const double watts = load.magnitude * boxes_->Volume(cell) / volume;
                        problem_.heat[cell] += watts;
                        cooling_.parts[p].watts += watts;
                    }
                }
            }
            if (!load.bodyId.empty()) {
                spots_.push_back({load.id, std::move(heated)});
            }
        } else if (load.kind == LoadKind::HeatSpot) {
            const std::string key = load.faceIds.empty() ? std::string() : load.faceIds.front();
            const auto index = request_.faceIndices.find(key);
            const std::size_t part = PartOf(BodyAndFace((*study_), key).bodyId);
            if (index == request_.faceIndices.end() || index->second < 0 || part >= bodies_.size()) {
                return "A face of " + load.name + " no longer exists";
            }
            const auto faces = kernel::KernelAdapter::EnumerateFaces(shapes_[part]);
            if (static_cast<std::size_t>(index->second) >= faces.size()) {
                return "A face of " + load.name + " no longer exists";
            }
            auto heated = UnderSpot((*boxes_), cells_[part], load, faces[static_cast<std::size_t>(index->second)].normal);
            double volume = 0.0;
            for (const auto cell : heated) {
                volume += boxes_->Volume(cell);
            }
            for (const auto cell : heated) {
                problem_.heat[cell] += load.magnitude * boxes_->Volume(cell) / volume;
            }
            cooling_.parts[part].watts += load.magnitude;
            spots_.push_back({load.id, std::move(heated)});
        }
    }
    return {};
}

kernel::Result<StudyResult> CoolingRun::ReadResults() {
    Stage(RunStage::Reading);
    auto& air = cooling_.air;
    air.lines = problem_.grid.lines;
    for (auto& axis : air.lines) {
        for (double& at : axis) {
            at *= 1000.0;
        }
    }
    air.part = std::move(problem_.grid.solid);
    air.temperature = std::move(solved_.temperature);
    air.velocity = std::move(solved_.velocity);
    for (const auto& v : air.velocity) {
        cooling_.fastest = std::max(cooling_.fastest, Length(v));
    }
    std::string hot;
    for (std::size_t p = 0; p < bodies_.size(); ++p) {
        auto& part = cooling_.parts[p];
        double sum = 0.0;
        double volume = 0.0;
        part.hottest = std::numeric_limits<double>::lowest();
        for (const auto cell : cells_[p]) {
            const auto at = boxes_->PlaceOf(cell);
            const double v = (air.lines[0][at[0] + 1] - air.lines[0][at[0]]) * (air.lines[1][at[1] + 1] - air.lines[1][at[1]]) * (air.lines[2][at[2] + 1] - air.lines[2][at[2]]);
            part.hottest = std::max(part.hottest, air.temperature[cell]);
            sum += v * air.temperature[cell];
            volume += v;
        }
        part.average = sum / volume;
        cooling_.watts += part.watts;
        if (part.hottest > study_->air.limit) {
            hot += (hot.empty() ? "" : ", ") + part.name;
        }
    }
    for (const auto& spot : spots_) {
        double hottest = std::numeric_limits<double>::lowest();
        for (const auto cell : spot.cells) {
            hottest = std::max(hottest, air.temperature[cell]);
        }
        result_.spots.push_back({spot.loadId, hottest});
    }
    cooling_.carriedAway = solved_.carriedAway;
    cooling_.radiated = solved_.radiated;
    cooling_.iterations = solved_.iterations;
    cooling_.settled = solved_.settled;
    cooling_.turbulent = problem_.turbulent;

    auto& values = result_.steps.emplace_back().temperature;
    const Temperatures temperatures(air, cells_);
    for (std::size_t p = 0; p < bodies_.size(); ++p) {
        MeshPart part{bodies_[p], Name(p), {result_.mesh.nodes.size(), 0}, {}, {p, p + 1}};
        AddSurface(result_.mesh, made_.surfaces[p], size_ / 60.0);
        part.nodes.end = result_.mesh.nodes.size();
        for (std::size_t n = part.nodes.begin; n < part.nodes.end; ++n) {
            values.push_back(temperatures.At(static_cast<int>(p), result_.mesh.nodes[n]));
        }
        result_.parts.push_back(std::move(part));
        if (const auto volume = kernel::KernelAdapter::ComputeVolume(shapes_[p])) {
            result_.massKg += std::abs(volume.value) * 1.0e-9 * MaterialOf((*study_), p).densityKgM3;
        }
    }
    if (!hot.empty()) {
        result_.warnings.push_back("Hotter than the limit of " + NumberText(study_->air.limit) + " \u00B0C: " + hot);
    }
    if (!cooling_.settled) {
        result_.warnings.push_back("The air did not become steady. It may swing in reality, and the temperatures are those of one moment");
    }
    if (made_.slanted > 0.35) {
        result_.warnings.push_back(
            "Many surfaces are round or stand at an angle. They are calculated as small steps, which makes them larger and the parts a little too cool. "
            "Turn the parts so that they follow the axes, or use a smaller size in Mesh Settings");
    }
    result_.cooling = std::move(cooling_);
    result_.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - started_).count();
    return Out::Success(std::move(result_));
}

} // namespace

kernel::Result<StudyResult> RunCooling(const RunRequest& request) {
    return CoolingRun(request).Run();
}

} // namespace spark3d::simulation
