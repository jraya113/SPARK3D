#include "print_warping.hpp"

#include "spark3d/solvers/solver_backend.hpp"
#include "stiffness.hpp"
#include "vec.hpp"
#include "work_folder.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <limits>
#include <locale>
#include <map>
#include <numeric>
#include <sstream>
#include <tuple>
#include <utility>
#include <vector>

namespace spark3d::simulation {

namespace {

using meshing::VolumeMesh;

constexpr double kBricks = 4000.0;    // About how many a part gets
constexpr double kMostBricks = 20000.0;
constexpr int kSamples = 4;           // In a brick along each axis
constexpr int kMostSlices = 20;       // Layers of bricks are put down together above that
constexpr double kLeast = 0.1;        // A brick with less plastic than this share is left out
constexpr int kLevels = 8;            // Steps between empty and full
constexpr int kPeels = 4;             // How often the bed may let go in one slice
constexpr double kAirCooling = 20.0;  // W/(m2 K), from the sides of the part to the air
constexpr double kPlasticHeat = 0.2;  // W/(m K), where the material has no value
constexpr const char* kJob = "slice";

/// Where straight lines through the body go in and out.
struct Crossing {
    double at = 0.0;
    double slant = 0.0; // How much of the way along the line leads away from the surface
    double wall = 0.0;  // mm, of solid plastic at this place of the surface
};

/// A brick with its share of plastic.
struct Brick {
    std::array<int, 3> place{};
    std::array<int, 8> nodes{};
    int slice = 0;
    double full = 0.0;  // Share of the brick that is in the body
    double solid = 0.0; // Share of that which lies in the walls
    double density = 1.0;
    Stiffness stiffness{};
    Strain strain{};    // Of the plastic, since it set
    int material = 0;
};

class Warping {
public:
    Warping(const RunRequest& request, VolumeMesh mesh)
        : request_(request),
          study_(request.study),
          mesh_(std::move(mesh)),
          axes_(PrintAxes(request.study.printing.up)) {}

    kernel::Result<StudyResult> Run() {
        using Out = kernel::Result<StudyResult>;
        Turn();
        MakeBricks();
        if (bricks_.empty()) {
            return Out::Failure("The part is too thin for this mesh. Choose smaller elements in Mesh Settings");
        }
        FindTemperatures();
        if (folder_.Path().empty()) {
            return Out::Failure("There is no folder for temporary files");
        }
        moved_.assign(nodes_.size(), Vec3{});
        hold_.assign(nodes_.size(), Vec3{});
        for (int slice = 0; slice < slices_; ++slice) {
            if (request_.onIteration) {
                request_.onIteration(slice + 1, slices_ + 1);
            }
            std::vector<Vec3> loads(nodes_.size());
            Shrink(loads, slice, [&](double) { return -shrink_[static_cast<std::size_t>(slice)]; });
            for (int peel = 0;; ++peel) {
                if (auto reason = Solve(slice, loads, false); !reason.empty() || Cancelled()) {
                    return Out::Failure(std::move(reason));
                }
                loads.assign(nodes_.size(), Vec3{});
                if (!LetGo(loads) || peel + 1 >= kPeels) {
                    waiting_ = loads;
                    break;
                }
            }
        }
        StudyResult result;
        result.study = study_;
        WarpResult warp;
        warp.strongestPull = strongest_;
        warp.loose = LooseShare();
        auto onBed = AtNodes();

        // Off the bed, and down to the temperature of the room
        if (request_.onIteration) {
            request_.onIteration(slices_ + 1, slices_ + 1);
        }
        std::vector<Vec3> loads = waiting_;
        for (std::size_t n = 0; n < nodes_.size(); ++n) {
            loads[n] = Minus(loads[n], hold_[n]);
        }
        Shrink(loads, -1, [&](double z) { return -study_.material.expansionPerK * (Around(z) - study_.freeTemperature); });
        if (auto reason = Solve(slices_ - 1, loads, true); !reason.empty() || Cancelled()) {
            return Out::Failure(std::move(reason));
        }
        Settle();
        warp.lift = Lift();
        result.steps = {AtNodes(), std::move(onBed)};
        result.warp = warp;
        result.mesh = std::move(mesh_);
        double plastic = 0.0;
        double thin = 0.0;
        double all = 0.0;
        for (const auto& b : bricks_) {
            plastic += b.full * (b.solid + (1.0 - b.solid) * b.density);
            thin += b.full < 0.6 ? b.full : 0.0;
            all += b.full;
        }
        result.massKg = plastic * size_[0] * size_[1] * size_[2] * study_.material.densityKgM3 * 1.0e-9;
        if (thin > 0.4 * all) {
            result.warnings.push_back("The elements are coarse for the thin places of this part. Choose smaller ones in Mesh Settings");
        }
        return Out::Success(std::move(result));
    }

private:
    [[nodiscard]] bool Cancelled() const { return request_.cancel && request_.cancel->load(); }

    /// The body as it stands on the print bed, with the bed at Z = 0.
    void Turn() {
        low_ = Vec3{std::numeric_limits<double>::max(), std::numeric_limits<double>::max(), std::numeric_limits<double>::max()};
        Vec3 high = Times(low_, -1.0);
        points_.reserve(mesh_.nodes.size());
        for (const auto& p : mesh_.nodes) {
            points_.push_back({Dot(p, axes_[0]), Dot(p, axes_[1]), Dot(p, axes_[2])});
            const auto& q = points_.back();
            low_ = {std::min(low_.x, q.x), std::min(low_.y, q.y), std::min(low_.z, q.z)};
            high = {std::max(high.x, q.x), std::max(high.y, q.y), std::max(high.z, q.z)};
        }
        for (auto& p : points_) {
            p = Minus(p, low_);
        }
        extent_ = Values(Minus(high, low_));
        plastic_ = study_.printing;
        plastic_.up = {0.0, 0.0, 1.0}; // Everything here is along the axes of the print.
    }

    void ChooseSizes() {
        double volume = 0.0;
        for (const auto& e : mesh_.elements) {
            const auto p = [&](std::size_t i) { return points_[static_cast<std::size_t>(e[i])]; };
            volume += std::abs(Dot(Cross(Minus(p(1), p(0)), Minus(p(2), p(0))), Minus(p(3), p(0)))) / 6.0;
        }
        const double wanted = study_.elementSize > 0.0 ? study_.elementSize : std::min(std::cbrt(volume / kBricks), AutomaticElementSize(request_.shape));
        // A flat part still needs several slices, because the later ones bend the earlier ones.
        count_[2] = std::max(6, static_cast<int>(std::ceil(extent_[2] / wanted - 1.0e-6)));
        double beside = wanted;
        const double most = volume / (extent_[2] / count_[2]) / (beside * beside);
        if (study_.elementSize <= 0.0 && most > 2.0 * kBricks) {
            beside *= std::sqrt(most / (2.0 * kBricks));
        }
        for (;;) {
            count_[0] = std::max(1, static_cast<int>(std::ceil(extent_[0] / beside - 1.0e-6)));
            count_[1] = std::max(1, static_cast<int>(std::ceil(extent_[1] / beside - 1.0e-6)));
            for (std::size_t k = 0; k < 3; ++k) {
                size_[k] = extent_[k] / count_[k];
            }
            if (volume / (size_[0] * size_[1] * size_[2]) <= kMostBricks) {
                break;
            }
            beside *= 1.2;
            count_[2] = std::max(6, static_cast<int>(count_[2] / 1.2));
        }
    }

    /// Where the lines along one axis cross the surface, in the order along each line.
    std::vector<std::vector<Crossing>> CrossingsAlong(std::size_t axis) const {
        const std::size_t u = (axis + 1) % 3;
        const std::size_t v = (axis + 2) % 3;
        const int across = count_[u] * kSamples;
        const int up = count_[v] * kSamples;
        const double du = extent_[u] / across;
        const double dv = extent_[v] / up;
        // Lines a hair off the middle do not run along the edges of the triangles.
        const double shiftU = 0.5 + 1.37e-4;
        const double shiftV = 0.5 + 2.91e-4;
        std::vector<std::vector<Crossing>> out(static_cast<std::size_t>(across) * static_cast<std::size_t>(up));
        const auto one = [&](int a, int b, int c) {
            const auto p = Values(points_[static_cast<std::size_t>(a)]);
            const auto q = Values(points_[static_cast<std::size_t>(b)]);
            const auto r = Values(points_[static_cast<std::size_t>(c)]);
            const double area = (q[u] - p[u]) * (r[v] - p[v]) - (r[u] - p[u]) * (q[v] - p[v]);
            if (area == 0.0) {
                return;
            }
            const Vec3 normal = Unit(Cross(Minus(points_[static_cast<std::size_t>(b)], points_[static_cast<std::size_t>(a)]),
                                           Minus(points_[static_cast<std::size_t>(c)], points_[static_cast<std::size_t>(a)])));
            const double steep = std::abs(normal.z);
            const double wall = std::max(plastic_.topAndBottom * steep, plastic_.wall * std::sqrt(std::max(0.0, 1.0 - steep * steep)));
            const int u0 = std::max(0, static_cast<int>(std::floor(std::min({p[u], q[u], r[u]}) / du - shiftU)));
            const int u1 = std::min(across - 1, static_cast<int>(std::ceil(std::max({p[u], q[u], r[u]}) / du - shiftU)));
            const int v0 = std::max(0, static_cast<int>(std::floor(std::min({p[v], q[v], r[v]}) / dv - shiftV)));
            const int v1 = std::min(up - 1, static_cast<int>(std::ceil(std::max({p[v], q[v], r[v]}) / dv - shiftV)));
            for (int j = v0; j <= v1; ++j) {
                for (int i = u0; i <= u1; ++i) {
                    const double x = (i + shiftU) * du;
                    const double y = (j + shiftV) * dv;
                    const double s = ((x - p[u]) * (r[v] - p[v]) - (r[u] - p[u]) * (y - p[v])) / area;
                    const double t = ((q[u] - p[u]) * (y - p[v]) - (x - p[u]) * (q[v] - p[v])) / area;
                    if (s >= 0.0 && t >= 0.0 && s + t <= 1.0) {
                        out[static_cast<std::size_t>(j) * static_cast<std::size_t>(across) + static_cast<std::size_t>(i)].push_back(
                            {p[axis] + s * (q[axis] - p[axis]) + t * (r[axis] - p[axis]), std::abs(Values(normal)[axis]), wall});
                    }
                }
            }
        };
        for (const auto& face : mesh_.faces) {
            for (const auto& t : face.triangles) {
                one(t[0], t[3], t[5]);
                one(t[3], t[1], t[4]);
                one(t[5], t[4], t[2]);
                one(t[3], t[4], t[5]);
            }
        }
        for (auto& line : out) {
            std::sort(line.begin(), line.end(), [](const Crossing& a, const Crossing& b) { return a.at < b.at; });
        }
        return out;
    }

    void MakeBricks() {
        ChooseSizes();
        const std::array<std::vector<std::vector<Crossing>>, 3> lines{CrossingsAlong(0), CrossingsAlong(1), CrossingsAlong(2)};
        const auto total = static_cast<std::size_t>(count_[0]) * static_cast<std::size_t>(count_[1]) * static_cast<std::size_t>(count_[2]);
        std::vector<int> inside(total, 0);
        std::vector<int> walls(total, 0);
        const std::array<int, 3> fine{count_[0] * kSamples, count_[1] * kSamples, count_[2] * kSamples};
        for (int z = 0; z < fine[2]; ++z) {
            for (int y = 0; y < fine[1]; ++y) {
                for (int x = 0; x < fine[0]; ++x) {
                    const std::array<int, 3> at{x, y, z};
                    bool in = false;
                    bool wall = false;
                    for (std::size_t back = 3; back-- > 0;) { // Upward first, which decides what is inside
                        const std::size_t u = (back + 1) % 3;
                        const std::size_t v = (back + 2) % 3;
                        const auto& line = lines[back][static_cast<std::size_t>(at[v]) * static_cast<std::size_t>(fine[u]) + static_cast<std::size_t>(at[u])];
                        const double here = (at[back] + 0.5) * extent_[back] / fine[back];
                        std::size_t below = 0;
                        while (below < line.size() && line[below].at <= here) {
                            ++below;
                        }
                        if (back == 2) {
                            in = below % 2 == 1;
                            if (!in) {
                                break;
                            }
                        }
                        const auto near = [&](const Crossing& c) { return std::abs(c.at - here) * c.slant < c.wall; };
                        wall = wall || (below > 0 && near(line[below - 1])) || (below < line.size() && near(line[below]));
                    }
                    const std::size_t b = Index({x / kSamples, y / kSamples, z / kSamples});
                    inside[b] += in ? 1 : 0;
                    walls[b] += in && wall ? 1 : 0;
                }
            }
        }
        constexpr double kAll = kSamples * kSamples * kSamples;
        const int together = (count_[2] + kMostSlices - 1) / kMostSlices;
        slices_ = (count_[2] + together - 1) / together;
        std::vector<int> number(total, -1);
        for (int z = 0; z < count_[2]; ++z) {
            for (int y = 0; y < count_[1]; ++y) {
                for (int x = 0; x < count_[0]; ++x) {
                    const std::size_t i = Index({x, y, z});
                    if (inside[i] < kLeast * kAll) {
                        continue;
                    }
                    Brick b;
                    b.place = {x, y, z};
                    b.slice = z / together;
                    b.full = inside[i] / kAll;
                    b.solid = static_cast<double>(walls[i]) / inside[i];
                    if (!plastic_.IsSolid()) {
                        const Vec3 p = Plus(low_, Vec3{(x + 0.5) * size_[0], (y + 0.5) * size_[1], (z + 0.5) * size_[2]});
                        const Vec3 model = Plus(Plus(Times(axes_[0], p.x), Times(axes_[1], p.y)), Times(axes_[2], p.z));
                        b.density = study_.printing.denser.DensityAt(model, study_.printing.infill);
                    }
                    number[i] = static_cast<int>(bricks_.size());
                    bricks_.push_back(b);
                }
            }
        }
        WaitForTheBed(number);
        NumberNodes();
        ChooseMaterials();
    }

    [[nodiscard]] std::size_t Index(const std::array<int, 3>& p) const {
        return (static_cast<std::size_t>(p[2]) * static_cast<std::size_t>(count_[1]) + static_cast<std::size_t>(p[1])) * static_cast<std::size_t>(count_[0]) +
               static_cast<std::size_t>(p[0]);
    }

    /// What starts in the air rests on supports, which do not pull on it. It joins the part in the
    /// slice that connects both. What never does is left out.
    void WaitForTheBed(const std::vector<int>& number) {
        std::vector<int> joins(bricks_.size(), -1);
        std::vector<std::size_t> open;
        std::vector<std::vector<std::size_t>> later(static_cast<std::size_t>(slices_));
        const auto reach = [&](std::size_t b, int slice) {
            if (joins[b] >= 0) {
                return;
            }
            if (bricks_[b].slice > slice) {
                later[static_cast<std::size_t>(bricks_[b].slice)].push_back(b);
                return;
            }
            joins[b] = slice;
            open.push_back(b);
        };
        for (int slice = 0; slice < slices_; ++slice) {
            for (std::size_t b = 0; slice == 0 && b < bricks_.size(); ++b) {
                if (bricks_[b].place[2] == 0) {
                    reach(b, 0);
                }
            }
            for (const std::size_t b : later[static_cast<std::size_t>(slice)]) {
                reach(b, slice);
            }
            while (!open.empty()) {
                const std::size_t b = open.back();
                open.pop_back();
                for (std::size_t k = 0; k < 3; ++k) {
                    for (const int step : {-1, 1}) {
                        auto next = bricks_[b].place;
                        next[k] += step;
                        if (next[k] < 0 || next[k] >= count_[k]) {
                            continue;
                        }
                        if (const int n = number[Index(next)]; n >= 0) {
                            reach(static_cast<std::size_t>(n), slice);
                        }
                    }
                }
            }
        }
        std::vector<Brick> kept;
        for (std::size_t b = 0; b < bricks_.size(); ++b) {
            if (joins[b] >= 0) {
                kept.push_back(bricks_[b]);
                kept.back().slice = joins[b];
            }
        }
        bricks_ = std::move(kept);
    }

    void NumberNodes() {
        const auto wide = static_cast<std::size_t>(count_[0] + 1);
        const auto deep = static_cast<std::size_t>(count_[1] + 1);
        grid_.assign(wide * deep * static_cast<std::size_t>(count_[2] + 1), -1);
        for (auto& b : bricks_) {
            for (std::size_t c = 0; c < 8; ++c) {
                const std::array<int, 3> p{b.place[0] + kCorner[c][0], b.place[1] + kCorner[c][1], b.place[2] + kCorner[c][2]};
                int& node = grid_[(static_cast<std::size_t>(p[2]) * deep + static_cast<std::size_t>(p[1])) * wide + static_cast<std::size_t>(p[0])];
                if (node < 0) {
                    node = static_cast<int>(nodes_.size());
                    nodes_.push_back({p[0] * size_[0], p[1] * size_[1], p[2] * size_[2]});
                    share_.push_back(0.0);
                    from_.push_back(b.slice);
                    bed_.push_back(p[2] == 0 ? 0.0 : -1.0);
                }
                b.nodes[c] = node;
                const auto n = static_cast<std::size_t>(node);
                from_[n] = std::min(from_[n], b.slice);
                share_[n] += b.full;
                if (p[2] == 0) {
                    bed_[n] += 0.25 * b.full * size_[0] * size_[1];
                }
            }
        }
        // The brick on the bed that is nearest to the middle always stays, so that the part cannot float.
        Vec3 middle{};
        double area = 0.0;
        for (std::size_t n = 0; n < nodes_.size(); ++n) {
            if (bed_[n] > 0.0) {
                middle = Plus(middle, Times(nodes_[n], bed_[n]));
                area += bed_[n];
            }
        }
        middle = Times(middle, 1.0 / area);
        double nearest = std::numeric_limits<double>::max();
        const Brick* chosen = nullptr;
        for (const auto& b : bricks_) {
            const Vec3 at = Plus(nodes_[static_cast<std::size_t>(b.nodes[0])], {0.5 * size_[0], 0.5 * size_[1], 0.0});
            if (b.place[2] == 0 && Length(Minus(at, middle)) < nearest) {
                nearest = Length(Minus(at, middle));
                chosen = &b;
            }
        }
        held_.assign(nodes_.size(), false);
        for (std::size_t n = 0; n < nodes_.size(); ++n) {
            held_[n] = bed_[n] > 0.0;
        }
        for (std::size_t c = 0; chosen && c < 4; ++c) {
            anchors_.push_back(static_cast<std::size_t>(chosen->nodes[c]));
        }
    }

    void ChooseMaterials() {
        std::map<std::tuple<int, int, double>, int> known;
        const PrintedPlastic walls(study_.material, plastic_);
        for (auto& b : bricks_) {
            const int full = std::max(1, static_cast<int>(std::lround(b.full * kLevels)));
            const int solid = static_cast<int>(std::lround(b.solid * kLevels));
            const auto [it, isNew] = known.try_emplace({full, solid, b.density}, static_cast<int>(materials_.size()));
            if (isNew) {
                Printing own = plastic_;
                own.infill = b.density;
                const auto infill = PrintedPlastic(study_.material, own).Infill();
                Stiffness mixed{};
                for (std::size_t i = 0; i < 6; ++i) {
                    for (std::size_t j = 0; j < 6; ++j) {
                        const double share = static_cast<double>(solid) / kLevels;
                        mixed[i][j] = static_cast<double>(full) / kLevels * (share * walls.Solid()[i][j] + (1.0 - share) * infill[i][j]);
                    }
                }
                materials_.push_back(mixed);
            }
            b.material = it->second;
            b.stiffness = materials_[static_cast<std::size_t>(it->second)];
        }
    }

    /// What is around the plastic at a height: the warm bed fades into the air, as in a rod that is
    /// warm at one end and cooled along its sides.
    [[nodiscard]] double Around(double z) const {
        const auto& heat = study_.printing.heat;
        return heat.air + (heat.bed - heat.air) * std::exp(-z / fade_);
    }

    void FindTemperatures() {
        double plastic = 0.0;
        std::map<std::array<int, 2>, int> bottom;
        for (const auto& b : bricks_) {
            if (b.place[2] == 0) {
                plastic += b.full * (b.solid + (1.0 - b.solid) * b.density) * size_[0] * size_[1];
                bottom[{b.place[0], b.place[1]}] = 1;
            }
        }
        double around = 0.0;
        for (const auto& [p, one] : bottom) {
            for (const int step : {-1, 1}) {
                around += bottom.contains({p[0] + step, p[1]}) ? 0.0 : size_[1];
                around += bottom.contains({p[0], p[1] + step}) ? 0.0 : size_[0];
            }
        }
        const double carries = study_.material.conductivityWmK > 0.0 ? study_.material.conductivityWmK : kPlasticHeat;
        fade_ = 1000.0 * std::sqrt(carries * plastic * 1.0e-6 / (kAirCooling * around * 1.0e-3));
        shrink_.assign(static_cast<std::size_t>(slices_), 0.0);
        std::vector<int> count(shrink_.size(), 0);
        for (const auto& b : bricks_) {
            const auto s = static_cast<std::size_t>(b.slice);
            shrink_[s] += std::max(0.0, study_.printing.heat.sets - Around((b.place[2] + 0.5) * size_[2]));
            ++count[s];
        }
        for (std::size_t s = 0; s < shrink_.size(); ++s) {
            shrink_[s] *= study_.material.expansionPerK / std::max(1, count[s]);
        }
    }

    /// Adds the forces of plastic that wants to change its size by `amount` in every direction, in
    /// one slice or in all of them, and counts that as a size at which it is free of stress.
    template <typename Amount>
    void Shrink(std::vector<Vec3>& loads, int slice, const Amount& amount) {
        for (auto& b : bricks_) {
            if (slice >= 0 && b.slice != slice) {
                continue;
            }
            const double change = amount((b.place[2] + 0.5) * size_[2]);
            const auto stress = Product(b.stiffness, {change, change, change, 0.0, 0.0, 0.0});
            for (std::size_t c = 0; c < 8; ++c) {
                const Vec3 g = Times(SlopeOf(c), size_[0] * size_[1] * size_[2]);
                auto& load = loads[static_cast<std::size_t>(b.nodes[c])];
                load = Plus(load, {stress[0] * g.x + stress[3] * g.y + stress[5] * g.z, stress[3] * g.x + stress[1] * g.y + stress[4] * g.z,
                                   stress[5] * g.x + stress[4] * g.y + stress[2] * g.z});
            }
            for (std::size_t i = 0; i < 3; ++i) {
                b.strain[i] -= change;
            }
        }
        if (!waiting_.empty() && slice >= 0) {
            for (std::size_t n = 0; n < loads.size(); ++n) {
                loads[n] = Plus(loads[n], waiting_[n]);
            }
        }
    }

    /// Of the shape of a corner, in the middle of the brick.
    [[nodiscard]] Vec3 SlopeOf(std::size_t corner) const {
        return {(kCorner[corner][0] ? 0.25 : -0.25) / size_[0], (kCorner[corner][1] ? 0.25 : -0.25) / size_[1],
                (kCorner[corner][2] ? 0.25 : -0.25) / size_[2]};
    }

    [[nodiscard]] bool IsHeld(std::size_t node) const { return held_[node]; }

    /// Solves for the slices so far and adds the result to what there was. `free` takes the part off
    /// the bed. Returns why that failed, or nothing.
    std::string Solve(int slice, const std::vector<Vec3>& loads, bool free) {
        std::vector<int> number(nodes_.size(), -1);
        std::vector<std::size_t> used;
        std::ostringstream out;
        out.imbue(std::locale::classic());
        out.precision(12);
        out << "*HEADING\nSPARK3D\n*NODE, NSET=NALL\n";
        for (std::size_t n = 0; n < nodes_.size(); ++n) {
            if (from_[n] <= slice) {
                number[n] = static_cast<int>(used.size()) + 1;
                used.push_back(n);
                out << number[n] << ", " << nodes_[n].x << ", " << nodes_[n].y << ", " << nodes_[n].z << '\n';
            }
        }
        std::vector<std::vector<std::size_t>> groups(materials_.size());
        for (std::size_t b = 0; b < bricks_.size(); ++b) {
            if (bricks_[b].slice <= slice) {
                groups[static_cast<std::size_t>(bricks_[b].material)].push_back(b);
            }
        }
        for (std::size_t m = 0; m < groups.size(); ++m) {
            if (groups[m].empty()) {
                continue;
            }
            out << "*ELEMENT, TYPE=C3D8I, ELSET=M" << m << '\n';
            for (const std::size_t b : groups[m]) {
                out << b + 1;
                for (const int n : bricks_[b].nodes) {
                    out << ", " << number[static_cast<std::size_t>(n)];
                }
                out << '\n';
            }
            out << "*MATERIAL, NAME=M" << m << '\n';
            WriteStiffness(out, materials_[m]);
            out << "*SOLID SECTION, ELSET=M" << m << ", MATERIAL=M" << m << '\n';
        }
        if (!free && Gives()) {
            WriteSprings(out, used, number);
        }
        out << "*BOUNDARY\n";
        if (free) {
            WriteThreePoints(out, number);
        } else {
            for (const std::size_t n : used) {
                if (IsHeld(n)) {
                    out << number[n] << (Gives() ? ", 3, 3\n" : ", 1, 3\n");
                }
            }
        }
        out << "*STEP\n*STATIC\n*CLOAD\n";
        for (const std::size_t n : used) {
            const auto f = Values(loads[n]);
            for (std::size_t k = 0; k < 3; ++k) {
                if (f[k] != 0.0) {
                    out << number[n] << ", " << k + 1 << ", " << f[k] << '\n';
                }
            }
        }
        out << "*NODE FILE\nU, RF\n*END STEP\n";
        {
            std::ofstream file(folder_.Path() / (std::string(kJob) + ".inp"), std::ios::binary);
            file << out.str();
            file.close();
            if (!file) {
                return "The input for CalculiX could not be written. The disk may be full";
            }
        }
        solvers::SolverJob job;
        job.name = kJob;
        job.workDir = folder_.Path();
        job.executable = request_.solver;
        job.cancelToken = request_.cancel;
        job.onLogLine = request_.onLog;
        const auto run = solvers::SolverRegistry::Standard().Run(solvers::kCalculixId, job);
        if (run.cancelled) {
            return {};
        }
        if (!run.ok || run.logText.find("*ERROR") != std::string::npos) {
            return "CalculiX could not solve slice " + std::to_string(slice + 1) + ". " + run.error;
        }
        auto steps = ReadFrd(folder_.Path() / (std::string(kJob) + ".frd"), used.size());
        if (!steps) {
            return steps.error;
        }
        const auto& step = steps.value.front();
        if (step.displacement.size() != used.size() || step.force.size() != used.size()) {
            return "CalculiX wrote no movement";
        }
        std::vector<Vec3> change(nodes_.size());
        for (std::size_t i = 0; i < used.size(); ++i) {
            const std::size_t n = used[i];
            change[n] = step.displacement[i];
            moved_[n] = Plus(moved_[n], change[n]);
            if (!free && IsHeld(n)) {
                Vec3 more = Minus(step.force[i], loads[n]);
                if (Gives()) {
                    more.x = -SpringAt(n) * change[n].x;
                    more.y = -SpringAt(n) * change[n].y;
                }
                hold_[n] = Plus(hold_[n], more);
            }
        }
        for (auto& b : bricks_) {
            if (b.slice > slice) {
                continue;
            }
            for (std::size_t c = 0; c < 8; ++c) {
                const Vec3 u = change[static_cast<std::size_t>(b.nodes[c])];
                const Vec3 g = SlopeOf(c);
                const Strain part{u.x * g.x, u.y * g.y, u.z * g.z, u.x * g.y + u.y * g.x, u.y * g.z + u.z * g.y, u.z * g.x + u.x * g.z};
                for (std::size_t i = 0; i < 6; ++i) {
                    b.strain[i] += part[i];
                }
            }
        }
        return {};
    }

    /// The bed, or the first layers on it, give way a little when the part pulls along it.
    [[nodiscard]] bool Gives() const { return study_.printing.heat.bedStiffness > 0.0; }
    [[nodiscard]] double SpringAt(std::size_t node) const { return study_.printing.heat.bedStiffness * bed_[node]; }

    void WriteSprings(std::ostream& out, const std::vector<std::size_t>& used, const std::vector<int>& number) const {
        std::map<double, std::vector<int>> groups; // Nodes with the same stiffness
        for (const std::size_t n : used) {
            if (IsHeld(n)) {
                groups[SpringAt(n)].push_back(number[n]);
            }
        }
        std::size_t element = bricks_.size();
        int set = 0;
        for (const auto& [stiffness, nodes] : groups) {
            for (const int direction : {1, 2}) {
                ++set;
                out << "*ELEMENT, TYPE=SPRING1, ELSET=G" << set << '\n';
                for (const int node : nodes) {
                    out << ++element << ", " << node << '\n';
                }
                // CalculiX rejects a stiffness without a decimal point.
                out << "*SPRING, ELSET=G" << set << '\n' << direction << '\n' << std::showpoint << stiffness << std::noshowpoint << '\n';
            }
        }
    }

    static void WriteStiffness(std::ostream& out, const Stiffness& c) {
        // Pairs of directions in the order that CalculiX reads. It counts XY, XZ, YZ.
        constexpr std::array<std::size_t, 6> order{0, 1, 2, 3, 5, 4};
        out << "*ELASTIC, TYPE=ANISO\n";
        int written = 0;
        for (std::size_t j = 0; j < 6; ++j) {
            for (std::size_t i = 0; i <= j; ++i) {
                out << (written == 0 ? "" : written % 8 == 0 ? ",\n" : ", ") << c[order[i]][order[j]];
                ++written;
            }
        }
        out << '\n';
    }

    /// Holds a part that is loaded in balance, so that it neither moves away nor turns.
    void WriteThreePoints(std::ostream& out, const std::vector<int>& number) const {
        const std::size_t a = anchors_[0];
        std::size_t b = anchors_[1];
        std::size_t c = anchors_[3];
        for (std::size_t n = 0; n < nodes_.size(); ++n) { // As far away as possible, on the bed and along both axes
            if (bed_[n] > 0.0) {
                if (nodes_[n].y == nodes_[a].y && std::abs(nodes_[n].x - nodes_[a].x) > std::abs(nodes_[b].x - nodes_[a].x)) {
                    b = n;
                }
                if (nodes_[n].x == nodes_[a].x && std::abs(nodes_[n].y - nodes_[a].y) > std::abs(nodes_[c].y - nodes_[a].y)) {
                    c = n;
                }
            }
        }
        out << number[a] << ", 1, 3\n" << number[b] << ", 2, 3\n" << number[c] << ", 3, 3\n";
    }

    /// Lets the bed go where the part pulls harder than it sticks. `loads` gets the forces that this
    /// sets free. False when nothing comes loose.
    bool LetGo(std::vector<Vec3>& loads) {
        bool any = false;
        const double grip = study_.printing.heat.grip;
        for (std::size_t n = 0; n < nodes_.size(); ++n) {
            if (!IsHeld(n) || std::find(anchors_.begin(), anchors_.end(), n) != anchors_.end()) {
                continue;
            }
            const double pull = -hold_[n].z / bed_[n]; // The bed pulls down where the part wants to lift.
            strongest_ = std::max(strongest_, std::min(pull, grip > 0.0 ? grip : pull));
            if (grip > 0.0 && pull > grip) {
                loads[n] = Minus(loads[n], hold_[n]);
                hold_[n] = {};
                held_[n] = false;
                any = true;
            }
        }
        return any;
    }

    [[nodiscard]] double LooseShare() const {
        double loose = 0.0;
        double all = 0.0;
        for (std::size_t n = 0; n < nodes_.size(); ++n) {
            all += std::max(0.0, bed_[n]);
            loose += held_[n] ? 0.0 : std::max(0.0, bed_[n]);
        }
        return loose / all;
    }

    /// Moves and turns the part back to where it fits its own shape best.
    void Settle() {
        double all = 0.0;
        Vec3 middle{};
        Vec3 way{};
        for (std::size_t n = 0; n < nodes_.size(); ++n) {
            all += share_[n];
            middle = Plus(middle, Times(nodes_[n], share_[n]));
            way = Plus(way, Times(moved_[n], share_[n]));
        }
        middle = Times(middle, 1.0 / all);
        way = Times(way, 1.0 / all);
        Matrix<3> inertia{};
        Vec3 spin{};
        for (std::size_t n = 0; n < nodes_.size(); ++n) {
            const Vec3 r = Minus(nodes_[n], middle);
            const auto v = Values(r);
            for (std::size_t i = 0; i < 3; ++i) {
                for (std::size_t j = 0; j < 3; ++j) {
                    inertia[i][j] += share_[n] * ((i == j ? Dot(r, r) : 0.0) - v[i] * v[j]);
                }
            }
            spin = Plus(spin, Times(Cross(r, moved_[n]), share_[n]));
        }
        const auto inverse = InverseOf(inertia);
        const auto s = Values(spin);
        std::array<double, 3> t{};
        for (std::size_t i = 0; i < 3; ++i) {
            for (std::size_t j = 0; j < 3; ++j) {
                t[i] += inverse[i][j] * s[j];
            }
        }
        const Vec3 turn{t[0], t[1], t[2]};
        for (std::size_t n = 0; n < nodes_.size(); ++n) {
            moved_[n] = Minus(Minus(moved_[n], way), Cross(turn, Minus(nodes_[n], middle)));
        }
    }

    /// How uneven the side that was on the bed is, with the part turned so that this is least.
    [[nodiscard]] double Lift() const {
        Matrix<3> a{};
        std::array<double, 3> rhs{};
        for (std::size_t n = 0; n < nodes_.size(); ++n) {
            if (bed_[n] > 0.0) {
                const std::array<double, 3> row{1.0, nodes_[n].x - 0.5 * extent_[0], nodes_[n].y - 0.5 * extent_[1]};
                for (std::size_t i = 0; i < 3; ++i) {
                    rhs[i] += bed_[n] * row[i] * moved_[n].z;
                    for (std::size_t j = 0; j < 3; ++j) {
                        a[i][j] += bed_[n] * row[i] * row[j];
                    }
                }
            }
        }
        const auto inverse = InverseOf(a);
        std::array<double, 3> plane{};
        for (std::size_t i = 0; i < 3; ++i) {
            for (std::size_t j = 0; j < 3; ++j) {
                plane[i] += inverse[i][j] * rhs[j];
            }
        }
        double low = std::numeric_limits<double>::max();
        double high = -low;
        for (std::size_t n = 0; n < nodes_.size(); ++n) {
            if (bed_[n] > 0.0) {
                const double z = moved_[n].z - plane[0] - plane[1] * (nodes_[n].x - 0.5 * extent_[0]) - plane[2] * (nodes_[n].y - 0.5 * extent_[1]);
                low = std::min(low, z);
                high = std::max(high, z);
            }
        }
        return high - low;
    }

    /// The movement and the stress at the nodes of the mesh, along the axes of the model.
    [[nodiscard]] ResultStep AtNodes() const {
        std::vector<Strain> strain(nodes_.size(), Strain{});
        std::vector<double> solid(nodes_.size(), 0.0);
        for (const auto& b : bricks_) {
            for (const int node : b.nodes) {
                const auto n = static_cast<std::size_t>(node);
                solid[n] += b.full * b.solid / share_[n];
                for (std::size_t i = 0; i < 6; ++i) {
                    strain[n][i] += b.full * b.strain[i] / share_[n];
                }
            }
        }
        std::vector<int> brickAt(static_cast<std::size_t>(count_[0]) * static_cast<std::size_t>(count_[1]) * static_cast<std::size_t>(count_[2]), -1);
        for (std::size_t b = 0; b < bricks_.size(); ++b) {
            brickAt[Index(bricks_[b].place)] = static_cast<int>(b);
        }
        std::vector<char> outside(points_.size(), 0);
        for (const auto& face : mesh_.faces) {
            for (const int n : face.nodes) {
                outside[static_cast<std::size_t>(n)] = 1;
            }
        }
        std::map<double, PrintedPlastic> plastics;
        ResultStep out;
        out.displacement.resize(points_.size());
        out.stress.resize(points_.size());
        out.use.resize(points_.size());
        out.layerUse.resize(points_.size());
        for (std::size_t n = 0; n < points_.size(); ++n) {
            const auto p = Values(points_[n]);
            const Brick* brick = BrickNear(p, brickAt);
            if (!brick) {
                continue;
            }
            Vec3 moved{};
            Strain here{};
            double walls = 0.0;
            for (std::size_t c = 0; c < 8; ++c) {
                double shape = 1.0;
                for (std::size_t k = 0; k < 3; ++k) {
                    const double l = p[k] / size_[k] - brick->place[k]; // A little outside when the brick there is left out
                    shape *= kCorner[c][k] ? l : 1.0 - l;
                }
                const auto node = static_cast<std::size_t>(brick->nodes[c]);
                moved = Plus(moved, Times(moved_[node], shape));
                walls += shape * solid[node];
                for (std::size_t i = 0; i < 6; ++i) {
                    here[i] += shape * strain[node][i];
                }
            }
            Printing own = plastic_;
            own.infill = brick->density;
            const auto& plastic = plastics.try_emplace(brick->density, study_.material, own).first->second;
            const auto load = outside[n] || walls > 0.5 ? plastic.InSolid(here) : plastic.InInfill(here);
            out.displacement[n] = Plus(Plus(Times(axes_[0], moved.x), Times(axes_[1], moved.y)), Times(axes_[2], moved.z));
            out.stress[n] = FromAxes(load.stress, axes_);
            out.use[n] = load.use;
            out.layerUse[n] = load.layerUse;
        }
        return out;
    }

    [[nodiscard]] const Brick* BrickNear(const std::array<double, 3>& p, const std::vector<int>& brickAt) const {
        std::array<int, 3> at{};
        for (std::size_t k = 0; k < 3; ++k) {
            at[k] = std::clamp(static_cast<int>(std::floor(p[k] / size_[k])), 0, count_[k] - 1);
        }
        const Brick* best = nullptr;
        double nearest = std::numeric_limits<double>::max();
        for (int reach = 0; reach <= 3 && !best; ++reach) {
            for (int z = std::max(0, at[2] - reach); z <= std::min(count_[2] - 1, at[2] + reach); ++z) {
                for (int y = std::max(0, at[1] - reach); y <= std::min(count_[1] - 1, at[1] + reach); ++y) {
                    for (int x = std::max(0, at[0] - reach); x <= std::min(count_[0] - 1, at[0] + reach); ++x) {
                        const int b = brickAt[Index({x, y, z})];
                        const Vec3 away{p[0] - (x + 0.5) * size_[0], p[1] - (y + 0.5) * size_[1], p[2] - (z + 0.5) * size_[2]};
                        if (b >= 0 && Length(away) < nearest) {
                            nearest = Length(away);
                            best = &bricks_[static_cast<std::size_t>(b)];
                        }
                    }
                }
            }
        }
        return best;
    }

    static constexpr int kCorner[8][3] = {{0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}, {0, 0, 1}, {1, 0, 1}, {1, 1, 1}, {0, 1, 1}};

    const RunRequest& request_;
    const Study& study_;
    VolumeMesh mesh_;
    std::array<Vec3, 3> axes_;
    Printing plastic_;          // With its upward direction along Z
    std::vector<Vec3> points_;  // Of the mesh, along the axes of the print
    Vec3 low_;                  // The corner of the part in those axes
    std::array<double, 3> extent_{};
    std::array<int, 3> count_{};
    std::array<double, 3> size_{}; // Of a brick
    std::vector<Brick> bricks_;
    std::vector<Stiffness> materials_;
    std::vector<int> grid_;
    std::vector<Vec3> nodes_;   // Of the bricks
    std::vector<double> share_; // Of the plastic around each node
    std::vector<int> from_;     // The slice with which a node comes
    std::vector<double> bed_;   // mm2 of the bed that a node stands for. -1 above it
    std::vector<bool> held_;
    std::vector<std::size_t> anchors_;
    std::vector<Vec3> moved_;
    std::vector<Vec3> hold_;    // N, with which the bed holds the part
    std::vector<Vec3> waiting_; // N, that came loose and still has to act
    std::vector<double> shrink_;
    double fade_ = 1.0;
    double strongest_ = 0.0;
    int slices_ = 0;
    WorkFolder folder_;
};

} // namespace

kernel::Result<StudyResult> RunWarping(const RunRequest& request, VolumeMesh mesh) {
    return Warping(request, std::move(mesh)).Run();
}

} // namespace spark3d::simulation
