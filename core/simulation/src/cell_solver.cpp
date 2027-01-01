#include "cell_solver.hpp"

#include "in_parallel.hpp"
#include "vec.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>
#include <utility>

namespace spark3d::simulation {

namespace {

constexpr int kCorners[8][3] = {{0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}, {0, 0, 1}, {1, 0, 1}, {1, 1, 1}, {0, 1, 1}};
constexpr int kMostRounds = 1500;
constexpr int kSmoothing = 3;             // Steps before and after the coarser level
constexpr std::size_t kSmallest = 900;    // Unknowns that are solved at once
constexpr double kSmoothFrom = 1.0 / 8.0; // Of the largest eigenvalue. The coarser level does the rest

/// The slopes of the 8 corners and of 3 more bubbles at a place of a cube with edges of 1. The bubbles
/// let a single cell bend, which makes thin walls as flexible as they are.
std::array<std::array<double, 3>, 11> Slopes(double x, double y, double z) {
    std::array<std::array<double, 3>, 11> out{};
    for (std::size_t i = 0; i < 8; ++i) {
        const double sx = kCorners[i][0] != 0 ? 1.0 : -1.0;
        const double sy = kCorners[i][1] != 0 ? 1.0 : -1.0;
        const double sz = kCorners[i][2] != 0 ? 1.0 : -1.0;
        const double fx = kCorners[i][0] != 0 ? x : 1.0 - x;
        const double fy = kCorners[i][1] != 0 ? y : 1.0 - y;
        const double fz = kCorners[i][2] != 0 ? z : 1.0 - z;
        out[i] = {sx * fy * fz, fx * sy * fz, fx * fy * sz};
    }
    out[8] = {4.0 - 8.0 * x, 0.0, 0.0};
    out[9] = {0.0, 4.0 - 8.0 * y, 0.0};
    out[10] = {0.0, 0.0, 4.0 - 8.0 * z};
    return out;
}

/// Strain in the order xx, yy, zz, xy, yz, zx.
std::array<double, 6> Strain(const std::array<double, 3>& slope, int axis) {
    switch (axis) {
    case 0: return {slope[0], 0.0, 0.0, slope[1], 0.0, slope[2]};
    case 1: return {0.0, slope[1], 0.0, slope[0], slope[2], 0.0};
    default: return {0.0, 0.0, slope[2], 0.0, slope[1], slope[0]};
    }
}

/// With Young's modulus 1.
std::array<double, 6> StressOf(const std::array<double, 6>& strain, double poisson) {
    const double lame = poisson / ((1.0 + poisson) * (1.0 - 2.0 * poisson));
    const double shear = 0.5 / (1.0 + poisson);
    const double sum = lame * (strain[0] + strain[1] + strain[2]);
    return {sum + 2.0 * shear * strain[0], sum + 2.0 * shear * strain[1], sum + 2.0 * shear * strain[2],
            shear * strain[3],             shear * strain[4],             shear * strain[5]};
}

std::array<double, 576> CellMatrix(double poisson) {
    constexpr std::size_t kAll = 33;
    std::vector<double> k(kAll * kAll, 0.0);
    const double g = 0.5 / std::sqrt(3.0);
    for (int point = 0; point < 8; ++point) {
        const auto slopes = Slopes(0.5 + (kCorners[point][0] != 0 ? g : -g), 0.5 + (kCorners[point][1] != 0 ? g : -g), 0.5 + (kCorners[point][2] != 0 ? g : -g));
        std::vector<std::array<double, 6>> strains;
        std::vector<std::array<double, 6>> stresses;
        for (std::size_t i = 0; i < kAll; ++i) {
            strains.push_back(Strain(slopes[i / 3], static_cast<int>(i % 3)));
            stresses.push_back(StressOf(strains.back(), poisson));
        }
        for (std::size_t i = 0; i < kAll; ++i) {
            for (std::size_t j = 0; j < kAll; ++j) {
                k[i * kAll + j] += 0.125 * std::inner_product(strains[i].begin(), strains[i].end(), stresses[j].begin(), 0.0);
            }
        }
    }
    for (std::size_t p = kAll; p-- > 24;) { // The bubbles take the shape that costs the least.
        for (std::size_t i = 0; i < p; ++i) {
            const double factor = k[i * kAll + p] / k[p * kAll + p];
            for (std::size_t j = 0; j < p; ++j) {
                k[i * kAll + j] -= factor * k[p * kAll + j];
            }
        }
    }
    std::array<double, 576> out{};
    for (std::size_t i = 0; i < 24; ++i) {
        for (std::size_t j = 0; j < 24; ++j) {
            out[i * 24 + j] = k[i * kAll + j];
        }
    }
    return out;
}

double Product(const std::vector<double>& a, const std::vector<double>& b) {
    return std::inner_product(a.begin(), a.end(), b.begin(), 0.0);
}

/// The corners of an eighth of a cell, as shares of the corners of the whole one.
std::array<std::array<double, 8>, 8> SharesOfPart(int part) {
    std::array<std::array<double, 8>, 8> out{};
    for (std::size_t i = 0; i < 8; ++i) {
        std::array<double, 3> at{};
        for (std::size_t axis = 0; axis < 3; ++axis) {
            at[axis] = 0.5 * ((part >> axis & 1) + kCorners[i][axis]);
        }
        for (std::size_t k = 0; k < 8; ++k) {
            out[i][k] = 1.0;
            for (std::size_t axis = 0; axis < 3; ++axis) {
                out[i][k] *= kCorners[k][axis] != 0 ? at[axis] : 1.0 - at[axis];
            }
        }
    }
    return out;
}

/// Adds the matrix of an eighth to that of the whole cell.
void AddPart(const double* part, const std::array<std::array<double, 8>, 8>& shares, std::array<double, 576>& whole) {
    std::array<double, 576> half{};
    for (std::size_t row = 0; row < 24; ++row) {
        for (std::size_t i = 0; i < 8; ++i) {
            for (std::size_t k = 0; k < 8; ++k) {
                for (std::size_t axis = 0; axis < 3; ++axis) {
                    half[row * 24 + 3 * k + axis] += part[row * 24 + 3 * i + axis] * shares[i][k];
                }
            }
        }
    }
    for (std::size_t i = 0; i < 8; ++i) {
        for (std::size_t k = 0; k < 8; ++k) {
            for (std::size_t axis = 0; axis < 3; ++axis) {
                for (std::size_t column = 0; column < 24; ++column) {
                    whole[(3 * k + axis) * 24 + column] += shares[i][k] * half[(3 * i + axis) * 24 + column];
                }
            }
        }
    }
}

} // namespace

CellSolver::Level CellSolver::MakeLevel(const std::array<int, 3>& count, const std::vector<int>& cells) {
    Level out;
    out.count = count;
    out.cells = cells;
    const auto nx = static_cast<std::size_t>(count[0]) + 1;
    const auto ny = static_cast<std::size_t>(count[1]) + 1;
    out.cellAt.assign(static_cast<std::size_t>(count[0]) * static_cast<std::size_t>(count[1]) * static_cast<std::size_t>(count[2]), -1);
    std::vector<int> nodeAt(nx * ny * (static_cast<std::size_t>(count[2]) + 1), -1);
    out.nodesOf.resize(cells.size());
    for (std::size_t c = 0; c < cells.size(); ++c) {
        out.cellAt[static_cast<std::size_t>(cells[c])] = static_cast<int>(c);
        const int x = cells[c] % count[0];
        const int y = cells[c] / count[0] % count[1];
        const int z = cells[c] / count[0] / count[1];
        for (std::size_t i = 0; i < 8; ++i) {
            const auto at = static_cast<std::size_t>(x + kCorners[i][0]) + nx * (static_cast<std::size_t>(y + kCorners[i][1]) + ny * static_cast<std::size_t>(z + kCorners[i][2]));
            if (nodeAt[at] < 0) {
                nodeAt[at] = static_cast<int>(out.cellsOf.size());
                out.cellsOf.push_back({-1, -1, -1, -1, -1, -1, -1, -1});
                out.nodePlaces.push_back(static_cast<int>(at));
            }
            out.nodesOf[c][i] = nodeAt[at];
            out.cellsOf[static_cast<std::size_t>(nodeAt[at])][i] = static_cast<int>(c);
        }
    }
    const std::size_t unknowns = 3 * out.cellsOf.size();
    for (auto* values : {&out.inverse, &out.guess, &out.rest, &out.move, &out.way, &out.out}) {
        values->assign(unknowns, 0.0);
    }
    for (std::size_t i = 0; i < unknowns; ++i) { // Anything uneven will do.
        out.guess[i] = (i % 2 == 0 ? 1.0 : -1.0) * (1.0 + 0.1 * static_cast<double>(i % 7));
    }
    out.forces.resize(kSize * cells.size());
    return out;
}

CellSolver::CellSolver(const std::array<int, 3>& count, double size, const std::vector<int>& cells, double youngMPa, double poisson)
    : size_(size), young_(youngMPa), poisson_(std::clamp(poisson, 0.0, 0.45)), matrix_(CellMatrix(poisson_)) {
    for (double& k : matrix_) {
        k *= young_ * size_;
    }
    for (std::size_t part = 0; part < 8; ++part) {
        AddPart(matrix_.data(), SharesOfPart(static_cast<int>(part)), parts_[part]);
    }
    levels_.push_back(MakeLevel(count, cells));
    while (3 * levels_.back().cellsOf.size() > kSmallest) {
        auto& fine = levels_.back();
        std::array<int, 3> half{};
        for (std::size_t i = 0; i < 3; ++i) {
            half[i] = (fine.count[i] + 1) / 2;
        }
        std::vector<int> joined;
        for (const int place : fine.cells) {
            joined.push_back(place % fine.count[0] / 2 + half[0] * (place / fine.count[0] % fine.count[1] / 2 + half[1] * (place / fine.count[0] / fine.count[1] / 2)));
        }
        std::sort(joined.begin(), joined.end());
        joined.erase(std::unique(joined.begin(), joined.end()), joined.end());
        if (joined.size() == fine.cells.size()) {
            break;
        }
        auto coarse = MakeLevel(half, joined);
        coarse.matrices.resize(joined.size());
        for (std::size_t n = 0; n < fine.cellsOf.size(); ++n) {
            const auto& around = fine.cellsOf[n];
            const auto cell = std::find_if(around.begin(), around.end(), [](int c) { return c >= 0; });
            const int place = fine.cells[static_cast<std::size_t>(*cell)];
            const std::array<int, 3> of{place % fine.count[0] / 2, place / fine.count[0] % fine.count[1] / 2, place / fine.count[0] / fine.count[1] / 2};
            const int above = coarse.cellAt[static_cast<std::size_t>(of[0] + half[0] * (of[1] + half[1] * of[2]))];
            const int nx = fine.count[0] + 1;
            const int ny = fine.count[1] + 1;
            const int at = fine.nodePlaces[n];
            fine.above.push_back(SpotIn(coarse, above, {0.5 * (at % nx), 0.5 * (at / nx % ny), 0.5 * (at / nx / ny)}));
        }
        levels_.push_back(std::move(coarse));
    }
    load_.assign(3 * levels_.front().cellsOf.size(), 0.0);
    moved_.assign(load_.size(), 0.0);
}

int CellSolver::NearestCell(const Level& level, const std::array<double, 3>& place) {
    std::array<int, 3> cell{};
    for (std::size_t i = 0; i < 3; ++i) {
        if (!(place[i] > -2.0 && place[i] < level.count[i] + 2.0)) {
            return -1;
        }
        cell[i] = static_cast<int>(std::floor(place[i]));
    }
    int best = -1;
    double nearest = 1.0e9;
    for (int z = cell[2] - 1; z <= cell[2] + 1; ++z) {
        for (int y = cell[1] - 1; y <= cell[1] + 1; ++y) {
            for (int x = cell[0] - 1; x <= cell[0] + 1; ++x) {
                if (x < 0 || y < 0 || z < 0 || x >= level.count[0] || y >= level.count[1] || z >= level.count[2]) {
                    continue;
                }
                const int found = level.cellAt[static_cast<std::size_t>(x) + static_cast<std::size_t>(level.count[0]) * (static_cast<std::size_t>(y) + static_cast<std::size_t>(level.count[1]) * static_cast<std::size_t>(z))];
                const auto away = [](double p, int low) { return std::max({0.0, low - p, p - low - 1.0}); };
                const double distance = std::hypot(away(place[0], x), away(place[1], y), away(place[2], z));
                if (found >= 0 && distance < nearest) {
                    nearest = distance;
                    best = found;
                }
            }
        }
    }
    return best;
}

CellSolver::Spot CellSolver::SpotIn(const Level& level, int cell, const std::array<double, 3>& place) {
    Spot out;
    if (cell < 0) {
        return out;
    }
    out.nodes = level.nodesOf[static_cast<std::size_t>(cell)];
    const int at = level.cells[static_cast<std::size_t>(cell)];
    const std::array<double, 3> in{place[0] - at % level.count[0], place[1] - at / level.count[0] % level.count[1], place[2] - at / level.count[0] / level.count[1]};
    for (std::size_t i = 0; i < 8; ++i) {
        out.shares[i] = 1.0;
        for (std::size_t axis = 0; axis < 3; ++axis) {
            out.shares[i] *= kCorners[i][axis] != 0 ? in[axis] : 1.0 - in[axis];
        }
    }
    return out;
}

int CellSolver::CellAt(const Vec3& at) const { return NearestCell(levels_.front(), Values(Times(at, 1.0 / size_))); }

void CellSolver::AddLoad(const Vec3& at, const Vec3& force) {
    const Spot spot = SpotIn(levels_.front(), CellAt(at), Values(Times(at, 1.0 / size_)));
    const auto f = Values(force);
    for (std::size_t i = 0; i < 8; ++i) {
        for (std::size_t axis = 0; axis < 3; ++axis) {
            load_[3 * static_cast<std::size_t>(spot.nodes[i]) + axis] += spot.shares[i] * f[axis];
        }
    }
}

void CellSolver::Hold(const Vec3& at, const Vec3& direction) {
    auto place = Values(Times(at, 1.0 / size_));
    int cell = CellAt(at);
    if (cell < 0) {
        return;
    }
    for (auto& level : levels_) {
        level.springs.push_back({SpotIn(level, cell, place), Values(Unit(direction))});
        if (&level != &levels_.back()) { // The same place in the cell of the next level that has this one
            const auto& next = *(&level + 1);
            const int of = level.cells[static_cast<std::size_t>(cell)];
            cell = next.cellAt[static_cast<std::size_t>(of % level.count[0] / 2 + next.count[0] * (of / level.count[0] % level.count[1] / 2 + next.count[1] * (of / level.count[0] / level.count[1] / 2)))];
            place = {0.5 * place[0], 0.5 * place[1], 0.5 * place[2]};
        }
    }
}

const double* CellSolver::MatrixOf(const Level& level, std::size_t cell) const {
    return level.matrices.empty() ? matrix_.data() : level.matrices[cell].data();
}

void CellSolver::Multiply(Level& level, const std::vector<double>& in, std::vector<double>& out) const {
    ForAll(level.cells.size(), [&](std::size_t c) {
        double* f = &level.forces[kSize * c];
        std::fill(f, f + kSize, 0.0);
        const double scale = level.scale.empty() ? 1.0 : level.scale[c];
        if (scale == 0.0) {
            return;
        }
        const double* matrix = MatrixOf(level, c);
        for (std::size_t j = 0; j < 8; ++j) {
            const double* u = &in[3 * static_cast<std::size_t>(level.nodesOf[c][j])];
            for (std::size_t axis = 0; axis < 3; ++axis) {
                const double value = scale * u[axis];
                const double* row = matrix + kSize * (3 * j + axis); // The matrix is symmetric.
                for (std::size_t i = 0; i < kSize; ++i) {
                    f[i] += value * row[i];
                }
            }
        }
    });
    ForAll(level.cellsOf.size(), [&](std::size_t n) {
        std::array<double, 3> sum{};
        for (std::size_t i = 0; i < 8; ++i) {
            if (const int c = level.cellsOf[n][i]; c >= 0) {
                const double* f = &level.forces[kSize * static_cast<std::size_t>(c) + 3 * i];
                sum = {sum[0] + f[0], sum[1] + f[1], sum[2] + f[2]};
            }
        }
        std::copy(sum.begin(), sum.end(), out.begin() + static_cast<std::ptrdiff_t>(3 * n));
    });
    for (const auto& [spot, d] : level.springs) {
        double along = 0.0;
        for (std::size_t i = 0; i < 8; ++i) {
            const double* u = &in[3 * static_cast<std::size_t>(spot.nodes[i])];
            along += spot.shares[i] * (d[0] * u[0] + d[1] * u[1] + d[2] * u[2]);
        }
        along *= young_ * size_;
        for (std::size_t i = 0; i < 8; ++i) {
            for (std::size_t axis = 0; axis < 3; ++axis) {
                out[3 * static_cast<std::size_t>(spot.nodes[i]) + axis] += along * spot.shares[i] * d[axis];
            }
        }
    }
}

void CellSolver::MakeCoarse(const std::vector<double>& stiffness, const std::array<std::array<std::array<double, 8>, 8>, 8>& kShares) {
    for (std::size_t l = 1; l < levels_.size(); ++l) {
        const auto& fine = levels_[l - 1];
        auto& level = levels_[l];
        ForAll(level.cells.size(), [&](std::size_t c) {
            auto& matrix = level.matrices[c];
            matrix.fill(0.0);
            const int place = level.cells[c];
            const std::array<int, 3> at{2 * (place % level.count[0]), 2 * (place / level.count[0] % level.count[1]), 2 * (place / level.count[0] / level.count[1])};
            for (std::size_t part = 0; part < 8; ++part) {
                const int x = at[0] + static_cast<int>(part & 1U);
                const int y = at[1] + static_cast<int>(part >> 1U & 1U);
                const int z = at[2] + static_cast<int>(part >> 2U);
                if (x >= fine.count[0] || y >= fine.count[1] || z >= fine.count[2]) {
                    continue;
                }
                const int cell = fine.cellAt[static_cast<std::size_t>(x) + static_cast<std::size_t>(fine.count[0]) * (static_cast<std::size_t>(y) + static_cast<std::size_t>(fine.count[1]) * static_cast<std::size_t>(z))];
                if (cell < 0) {
                    continue;
                }
                if (l == 1) {
                    const double scale = stiffness[static_cast<std::size_t>(cell)];
                    for (std::size_t i = 0; i < matrix.size(); ++i) {
                        matrix[i] += scale * parts_[part][i];
                    }
                } else {
                    AddPart(fine.matrices[static_cast<std::size_t>(cell)].data(), kShares[part], matrix);
                }
            }
        });
    }
}

void CellSolver::FindDiagonals() {
    for (auto& level : levels_) {
        auto& own = level.inverse;
        std::fill(own.begin(), own.end(), 0.0);
        for (std::size_t c = 0; c < level.cells.size(); ++c) {
            const double scale = level.scale.empty() ? 1.0 : level.scale[c];
            const double* matrix = MatrixOf(level, c);
            for (std::size_t i = 0; i < kSize; ++i) {
                own[3 * static_cast<std::size_t>(level.nodesOf[c][i / 3]) + i % 3] += scale * matrix[i * kSize + i];
            }
        }
        for (const auto& [spot, d] : level.springs) {
            for (std::size_t i = 0; i < kSize; ++i) {
                const double part = spot.shares[i / 3] * d[i % 3];
                double& at = own[3 * static_cast<std::size_t>(spot.nodes[i / 3]) + i % 3];
                at += at > 0.0 ? young_ * size_ * part * part : 0.0;
            }
        }
        for (double& at : own) {
            at = at > 0.0 ? 1.0 / at : 0.0;
        }
        if (&level == &levels_.back()) {
            break;
        }
        for (int i = level.most == 0.0 ? 0 : 7; i < 12; ++i) {
            Multiply(level, level.guess, level.out);
            double longest = 0.0;
            double energy = 0.0;
            for (std::size_t k = 0; k < own.size(); ++k) {
                energy += level.guess[k] * level.out[k];
                longest += own[k] > 0.0 ? level.guess[k] * level.guess[k] / own[k] : 0.0;
            }
            level.most = longest > 0.0 ? 1.2 * energy / longest : 1.0;
            const double shrink = longest > 0.0 ? 1.0 / std::sqrt(longest) : 1.0;
            for (std::size_t k = 0; k < own.size(); ++k) {
                level.guess[k] = own[k] * level.out[k] * shrink;
            }
        }
    }
}

void CellSolver::FactorLast() {
    // The last level as a full matrix, split into a triangle and its mirror image
    auto& last = levels_.back();
    const std::size_t n = 3 * last.cellsOf.size();
    last_.assign(n * n, 0.0);
    for (std::size_t c = 0; c < last.cells.size(); ++c) {
        const double scale = last.scale.empty() ? 1.0 : last.scale[c];
        const double* matrix = MatrixOf(last, c);
        for (std::size_t i = 0; i < kSize; ++i) {
            for (std::size_t j = 0; j < kSize; ++j) {
                last_[(3 * static_cast<std::size_t>(last.nodesOf[c][i / 3]) + i % 3) * n + 3 * static_cast<std::size_t>(last.nodesOf[c][j / 3]) + j % 3] += scale * matrix[i * kSize + j];
            }
        }
    }
    for (const auto& [spot, d] : last.springs) {
        for (std::size_t i = 0; i < kSize; ++i) {
            for (std::size_t j = 0; j < kSize; ++j) {
                last_[(3 * static_cast<std::size_t>(spot.nodes[i / 3]) + i % 3) * n + 3 * static_cast<std::size_t>(spot.nodes[j / 3]) + j % 3] +=
                    young_ * size_ * spot.shares[i / 3] * d[i % 3] * spot.shares[j / 3] * d[j % 3];
            }
        }
    }
    for (std::size_t j = 0; j < n; ++j) {
        double* row = &last_[j * n];
        const double own = row[j];
        double left = own - std::inner_product(row, row + j, row, 0.0);
        // Without material, or with next to nothing that holds it, a node stays where it is.
        const bool loose = last.inverse[j] == 0.0 || left <= 1.0e-12 * own;
        row[j] = loose ? 0.0 : std::sqrt(left);
        for (std::size_t i = j + 1; i < n; ++i) {
            double* below = &last_[i * n];
            below[j] = loose ? 0.0 : (below[j] - std::inner_product(row, row + j, below, 0.0)) / row[j];
        }
    }
}

void CellSolver::Prepare(const std::vector<double>& stiffness) {
    levels_.front().scale = stiffness;
    static const auto kShares = []() {
        std::array<std::array<std::array<double, 8>, 8>, 8> out{};
        for (std::size_t part = 0; part < 8; ++part) {
            out[part] = SharesOfPart(static_cast<int>(part));
        }
        return out;
    }();
    MakeCoarse(stiffness, kShares);
    FindDiagonals();

    FactorLast();
}

void CellSolver::SolveLast(const std::vector<double>& load, std::vector<double>& moved) const {
    const std::size_t n = load.size();
    for (std::size_t i = 0; i < n; ++i) {
        const double* row = &last_[i * n];
        moved[i] = row[i] > 0.0 ? (load[i] - std::inner_product(row, row + i, moved.begin(), 0.0)) / row[i] : 0.0;
    }
    for (std::size_t i = n; i-- > 0;) {
        const double* row = &last_[i * n];
        moved[i] = row[i] > 0.0 ? moved[i] / row[i] : 0.0;
        for (std::size_t j = 0; j < i; ++j) {
            moved[j] -= row[j] * moved[i];
        }
    }
}

/// Chebyshev's steps, which take away the errors that change from node to node.
void CellSolver::Smooth(Level& level, const std::vector<double>& load, std::vector<double>& moved, bool fromZero) const {
    const std::size_t size = load.size();
    const double middle = 0.5 * (1.0 + kSmoothFrom) * level.most;
    const double width = 0.5 * (1.0 - kSmoothFrom) * level.most;
    if (fromZero) {
        std::fill(moved.begin(), moved.end(), 0.0);
        level.rest = load;
    } else {
        Multiply(level, moved, level.out);
        for (std::size_t i = 0; i < size; ++i) {
            level.rest[i] = load[i] - level.out[i];
        }
    }
    double ratio = width / middle;
    for (std::size_t i = 0; i < size; ++i) {
        level.move[i] = level.inverse[i] * level.rest[i] / middle;
    }
    for (int step = 0;; ++step) {
        for (std::size_t i = 0; i < size; ++i) {
            moved[i] += level.move[i];
        }
        if (step + 1 == kSmoothing) {
            return;
        }
        Multiply(level, level.move, level.out);
        const double next = 1.0 / (2.0 * middle / width - ratio);
        for (std::size_t i = 0; i < size; ++i) {
            level.rest[i] -= level.out[i];
            level.move[i] = next * ratio * level.move[i] + 2.0 * next / width * level.inverse[i] * level.rest[i];
        }
        ratio = next;
    }
}

/// An approximate answer: smooth, let the coarser level find what is left, and smooth again.
void CellSolver::Improve(std::size_t l, const std::vector<double>& load, std::vector<double>& moved) {
    if (l + 1 == levels_.size()) {
        SolveLast(load, moved);
        return;
    }
    auto& level = levels_[l];
    auto& next = levels_[l + 1];
    Smooth(level, load, moved, true);
    Multiply(level, moved, level.out);
    std::vector<double> coarse(next.inverse.size(), 0.0);
    for (std::size_t n = 0; n < level.above.size(); ++n) {
        for (std::size_t axis = 0; axis < 3; ++axis) {
            const double rest = level.inverse[3 * n + axis] > 0.0 ? load[3 * n + axis] - level.out[3 * n + axis] : 0.0;
            for (std::size_t i = 0; i < 8; ++i) {
                coarse[3 * static_cast<std::size_t>(level.above[n].nodes[i]) + axis] += level.above[n].shares[i] * rest;
            }
        }
    }
    std::vector<double> found(coarse.size(), 0.0);
    Improve(l + 1, coarse, found);
    for (std::size_t n = 0; n < level.above.size(); ++n) {
        for (std::size_t axis = 0; axis < 3; ++axis) {
            if (level.inverse[3 * n + axis] > 0.0) {
                for (std::size_t i = 0; i < 8; ++i) {
                    moved[3 * n + axis] += level.above[n].shares[i] * found[3 * static_cast<std::size_t>(level.above[n].nodes[i]) + axis];
                }
            }
        }
    }
    Smooth(level, load, moved, false);
}

bool CellSolver::Solve(const std::vector<double>& stiffness, double tolerance, const std::atomic<bool>* cancel) {
    // Conjugate gradients, with coarser and coarser cells to find each direction
    Prepare(stiffness);
    auto& level = levels_.front();
    const std::size_t size = load_.size();
    const auto& own = level.inverse;
    std::vector<double> rest(size);
    std::vector<double> out(size);
    for (std::size_t i = 0; i < size; ++i) {
        moved_[i] = own[i] > 0.0 ? moved_[i] : 0.0;
    }
    Multiply(level, moved_, out);
    double all = 0.0;
    for (std::size_t i = 0; i < size; ++i) {
        rest[i] = own[i] > 0.0 ? load_[i] - out[i] : 0.0;
        all += load_[i] * load_[i] * own[i];
    }
    std::vector<double> step(size);
    std::vector<double> way(size, 0.0);
    double before = 1.0;
    for (rounds_ = 0; rounds_ < kMostRounds; ++rounds_) {
        double left = 0.0;
        for (std::size_t i = 0; i < size; ++i) {
            left += rest[i] * rest[i] * own[i];
        }
        if (!std::isfinite(left)) {
            break;
        }
        if (left <= tolerance * tolerance * all) {
            return true;
        }
        if (cancel != nullptr && cancel->load()) {
            return false;
        }
        Improve(0, rest, step);
        const double now = Product(step, rest);
        const double keep = rounds_ == 0 ? 0.0 : now / before;
        before = now;
        for (std::size_t i = 0; i < size; ++i) {
            way[i] = step[i] + keep * way[i];
        }
        Multiply(level, way, out);
        const double stepLength = now / Product(way, out);
        for (std::size_t i = 0; i < size; ++i) {
            moved_[i] += stepLength * way[i];
            rest[i] -= own[i] > 0.0 ? stepLength * out[i] : 0.0;
        }
    }
    std::fill(moved_.begin(), moved_.end(), 0.0);
    return false;
}

double CellSolver::Work() const { return Product(load_, moved_); }

std::vector<double> CellSolver::CellWork() const {
    std::vector<double> out(levels_.front().cells.size());
    ForAll(levels_.front().cells.size(), [&](std::size_t c) {
        std::array<double, kSize> u{};
        for (std::size_t i = 0; i < kSize; ++i) {
            u[i] = moved_[3 * static_cast<std::size_t>(levels_.front().nodesOf[c][i / 3]) + i % 3];
        }
        double sum = 0.0;
        for (std::size_t i = 0; i < kSize; ++i) {
            sum += u[i] * std::inner_product(u.begin(), u.end(), matrix_.begin() + static_cast<std::ptrdiff_t>(kSize * i), 0.0);
        }
        out[c] = std::max(0.0, sum);
    });
    return out;
}

std::vector<double> CellSolver::CellStress() const {
    const auto slopes = Slopes(0.5, 0.5, 0.5);
    std::vector<double> out(levels_.front().cells.size());
    ForAll(levels_.front().cells.size(), [&](std::size_t c) {
        std::array<double, 6> strain{};
        for (std::size_t i = 0; i < kSize; ++i) {
            const double u = moved_[3 * static_cast<std::size_t>(levels_.front().nodesOf[c][i / 3]) + i % 3] / size_;
            const auto part = Strain(slopes[i / 3], static_cast<int>(i % 3));
            for (std::size_t k = 0; k < 6; ++k) {
                strain[k] += part[k] * u;
            }
        }
        const auto s = StressOf(strain, poisson_);
        const double pull = (s[0] - s[1]) * (s[0] - s[1]) + (s[1] - s[2]) * (s[1] - s[2]) + (s[2] - s[0]) * (s[2] - s[0]);
        out[c] = young_ * std::sqrt(0.5 * pull + 3.0 * (s[3] * s[3] + s[4] * s[4] + s[5] * s[5]));
    });
    return out;
}

} // namespace spark3d::simulation
