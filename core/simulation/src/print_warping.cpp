#include "print_warping.hpp"

#include "print_warping_parts.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <map>
#include <tuple>
#include <utility>
#include <vector>

namespace spark3d::simulation::warping {

namespace {

constexpr int kLevels = 8;            // Steps between empty and full
constexpr int kPeels = 4;             // How often the bed may let go in one slice
constexpr double kAirCooling = 20.0;  // W/(m2 K), from the sides of the part to the air
constexpr double kPlasticHeat = 0.2;  // W/(m K), where the material has no value

} // namespace

Warping::Warping(const RunRequest& request, VolumeMesh mesh)
    : request_(request),
      study_(request.study),
      mesh_(std::move(mesh)),
      axes_(PrintAxes(request.study.printing.up)) {}

kernel::Result<StudyResult> Warping::Run() {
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

void Warping::WaitForTheBed(const std::vector<int>& number) {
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

void Warping::ChooseMaterials() {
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

void Warping::FindTemperatures() {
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

bool Warping::LetGo(std::vector<Vec3>& loads) {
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

double Warping::LooseShare() const {
    double loose = 0.0;
    double all = 0.0;
    for (std::size_t n = 0; n < nodes_.size(); ++n) {
        all += std::max(0.0, bed_[n]);
        loose += held_[n] ? 0.0 : std::max(0.0, bed_[n]);
    }
    return loose / all;
}

void Warping::Settle() {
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

double Warping::Lift() const {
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

ResultStep Warping::AtNodes() const {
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

} // namespace spark3d::simulation::warping

namespace spark3d::simulation {

using namespace warping;
using meshing::VolumeMesh;

kernel::Result<StudyResult> RunWarping(const RunRequest& request, VolumeMesh mesh) {
    return Warping(request, std::move(mesh)).Run();
}

} // namespace spark3d::simulation
