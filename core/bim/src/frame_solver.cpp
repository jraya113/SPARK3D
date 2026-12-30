#include "spark3d/bim/frame_solver.hpp"

#include <algorithm>
#include <cmath>
#include <deque>
#include <limits>
#include <optional>
#include <string>
#include <utility>

namespace spark3d::bim {

namespace {

constexpr std::size_t kSix = 6;
using Matrix12 = std::array<std::array<double, 12>, 12>;
using Vector12 = std::array<double, 12>;

/// The places of the sideways movement and its slope at both ends, with the sign of the slope
struct Bending {
    std::array<std::size_t, 4> at;
    std::array<double, 4> sign;
};
constexpr Bending kToSide{{1, 5, 7, 11}, {1.0, 1.0, 1.0, 1.0}};
constexpr Bending kUp{{2, 4, 8, 10}, {1.0, -1.0, 1.0, -1.0}};

struct Bar {
    std::array<Vec3, 3> axes{}; // Along, to the side, up
    double length = 0.0;
    Matrix12 stiffness{};
    std::vector<std::size_t> hinges; // Turns that the bar does not pass on
};

std::optional<Bar> BarOf(const std::vector<FrameNode>& nodes, const FrameBar& bar) {
    const Vec3& a = nodes[bar.from].at;
    const Vec3& b = nodes[bar.to].at;
    Bar out;
    const double l = out.length = std::hypot(b.x - a.x, b.y - a.y, b.z - a.z);
    if (!(l > 1e-6)) {
        return std::nullopt;
    }
    const Vec3 x{(b.x - a.x) / l, (b.y - a.y) / l, (b.z - a.z) / l};
    const double off = bar.side.x * x.x + bar.side.y * x.y + bar.side.z * x.z;
    Vec3 y{bar.side.x - x.x * off, bar.side.y - x.y * off, bar.side.z - x.z * off};
    const double size = std::hypot(y.x, y.y, y.z);
    if (!(size > 1e-6)) {
        return std::nullopt;
    }
    y = {y.x / size, y.y / size, y.z / size};
    out.axes = {x, y, {x.y * y.z - x.z * y.y, x.z * y.x - x.x * y.z, x.x * y.y - x.y * y.x}};

    auto& k = out.stiffness;
    const auto spring = [&](std::size_t i, double value) {
        k[i][i] = k[i + kSix][i + kSix] = value;
        k[i][i + kSix] = k[i + kSix][i] = -value;
    };
    spring(0, bar.e * bar.section.area / l);
    spring(3, bar.g * bar.section.torsion / l);
    const std::array<std::array<double, 4>, 4> shape{{{12.0, 6.0 * l, -12.0, 6.0 * l},
                                                      {6.0 * l, 4.0 * l * l, -6.0 * l, 2.0 * l * l},
                                                      {-12.0, -6.0 * l, 12.0, -6.0 * l},
                                                      {6.0 * l, 2.0 * l * l, -6.0 * l, 4.0 * l * l}}};
    const auto bend = [&](const Bending& p, const Bending& q, double inertia) {
        for (std::size_t i = 0; i < 4; ++i) {
            for (std::size_t j = 0; j < 4; ++j) {
                k[p.at[i]][q.at[j]] += shape[i][j] * p.sign[i] * q.sign[j] * bar.e * inertia / (l * l * l);
            }
        }
    };
    bend(kToSide, kToSide, bar.section.iz);
    bend(kUp, kUp, bar.section.iy);
    bend(kToSide, kUp, bar.section.iyz);
    bend(kUp, kToSide, bar.section.iyz);
    if (bar.isHingedFrom) {
        out.hinges.insert(out.hinges.end(), {4, 5});
    }
    if (bar.isHingedTo) {
        out.hinges.insert(out.hinges.end(), {10, 11});
    }
    return out;
}

double Dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

/// What the ends give to a bar with an even load when they do not move
Vector12 LoadOf(const Bar& bar, const Vec3& load) {
    Vector12 out{};
    const double l = bar.length;
    out[0] = out[6] = Dot(load, bar.axes[0]) * l * 0.5;
    const auto bend = [&](const Bending& way, double q) {
        out[way.at[0]] = out[way.at[2]] = q * l * 0.5;
        out[way.at[1]] = q * l * l / 12.0 * way.sign[1];
        out[way.at[3]] = -q * l * l / 12.0 * way.sign[3];
    };
    bend(kToSide, Dot(load, bar.axes[1]));
    bend(kUp, Dot(load, bar.axes[2]));
    return out;
}

/// Takes the hinges out of the stiffness and the loads.
void Release(Bar& bar, std::vector<Vector12>& loads) {
    auto& k = bar.stiffness;
    const double most = std::max(k[4][4], k[5][5]);
    for (const std::size_t hinge : bar.hinges) {
        const double own = k[hinge][hinge];
        if (!(own > most * 1e-9)) {
            for (std::size_t i = 0; i < 12; ++i) { // Both ends are hinges, and the other one has taken all of it.
                k[hinge][i] = k[i][hinge] = 0.0;
            }
            continue;
        }
        const auto row = k[hinge];
        for (auto& load : loads) {
            const double moment = load[hinge];
            for (std::size_t i = 0; i < 12; ++i) {
                load[i] -= row[i] * moment / own;
            }
            load[hinge] = 0.0;
        }
        for (std::size_t i = 0; i < 12; ++i) {
            for (std::size_t j = 0; j < 12; ++j) {
                k[i][j] -= row[i] * row[j] / own;
            }
        }
        for (std::size_t i = 0; i < 12; ++i) {
            k[hinge][i] = k[i][hinge] = 0.0;
        }
    }
}

/// Numbers the nodes so that neighbors are close to each other (Cuthill and McKee).
std::vector<std::size_t> OrderOf(std::size_t count, const std::vector<FrameBar>& bars) {
    std::vector<std::vector<std::size_t>> near(count);
    for (const auto& bar : bars) {
        near[bar.from].push_back(bar.to);
        near[bar.to].push_back(bar.from);
    }
    const auto fewer = [&](std::size_t a, std::size_t b) { return near[a].size() < near[b].size(); };
    std::vector<std::size_t> starts(count);
    for (std::size_t i = 0; i < count; ++i) {
        starts[i] = i;
        std::stable_sort(near[i].begin(), near[i].end(), fewer);
    }
    std::stable_sort(starts.begin(), starts.end(), fewer);
    std::vector<std::size_t> place(count, count);
    std::size_t next = 0;
    for (const std::size_t start : starts) {
        std::deque<std::size_t> open{start};
        while (!open.empty()) {
            const std::size_t node = open.front();
            open.pop_front();
            if (place[node] != count) {
                continue;
            }
            place[node] = next++;
            open.insert(open.end(), near[node].begin(), near[node].end());
        }
    }
    return place;
}

/// A symmetric matrix of which each row is kept from its first value on. It is taken apart into L, D and L turned over.
class Skyline {
public:
    explicit Skyline(std::vector<std::size_t> first) : first_(std::move(first)) {
        for (std::size_t i = 0; i < first_.size(); ++i) {
            start_.push_back(size_);
            size_ += i - first_[i] + 1;
        }
        values_.assign(size_, 0.0);
    }

    double& At(std::size_t row, std::size_t column) { return values_[start_[row] + column - first_[row]]; }

    /// The row where the matrix gives way, or nothing
    std::optional<std::size_t> Decompose() {
        const std::size_t count = first_.size();
        std::vector<double> before(count);
        for (std::size_t i = 0; i < count; ++i) {
            before[i] = At(i, i);
        }
        for (std::size_t i = 0; i < count; ++i) {
            for (std::size_t j = first_[i]; j < i; ++j) {
                const std::size_t from = std::max(first_[i], first_[j]);
                double sum = At(i, j);
                const double* a = &At(i, from);
                const double* b = &At(j, from);
                for (std::size_t k = 0; k < j - from; ++k) {
                    sum -= a[k] * b[k];
                }
                At(i, j) = sum; // Still times D
            }
            double own = At(i, i);
            for (std::size_t j = first_[i]; j < i; ++j) {
                const double value = At(i, j);
                At(i, j) = value / At(j, j);
                own -= value * At(i, j);
            }
            if (!(own > 1e-10 * before[i])) {
                return i;
            }
            At(i, i) = own;
        }
        return std::nullopt;
    }

    void Solve(std::vector<double>& x) {
        const std::size_t count = first_.size();
        for (std::size_t i = 0; i < count; ++i) {
            for (std::size_t j = first_[i]; j < i; ++j) {
                x[i] -= At(i, j) * x[j];
            }
        }
        for (std::size_t i = 0; i < count; ++i) {
            x[i] /= At(i, i);
        }
        for (std::size_t i = count; i-- > 0;) {
            for (std::size_t j = first_[i]; j < i; ++j) {
                x[j] -= At(i, j) * x[i];
            }
        }
    }

    [[nodiscard]] static double SizeFor(const std::vector<std::size_t>& first) {
        double size = 0.0;
        for (std::size_t i = 0; i < first.size(); ++i) {
            size += static_cast<double>(i - first[i] + 1);
        }
        return size;
    }

private:
    std::vector<std::size_t> first_;
    std::vector<std::size_t> start_;
    std::size_t size_ = 0;
    std::vector<double> values_;
};

/// Turns forces or movements from the directions of the bar into those of space, or back.
Vector12 ToSpace(const Bar& bar, const Vector12& own) {
    Vector12 out{};
    for (std::size_t block = 0; block < 12; block += 3) {
        for (std::size_t i = 0; i < 3; ++i) {
            out[block] += bar.axes[i].x * own[block + i];
            out[block + 1] += bar.axes[i].y * own[block + i];
            out[block + 2] += bar.axes[i].z * own[block + i];
        }
    }
    return out;
}

Vector12 ToBar(const Bar& bar, const Vector12& space) {
    Vector12 out{};
    for (std::size_t block = 0; block < 12; block += 3) {
        const Vec3 p{space[block], space[block + 1], space[block + 2]};
        for (std::size_t i = 0; i < 3; ++i) {
            out[block + i] = Dot(bar.axes[i], p);
        }
    }
    return out;
}

Matrix12 InSpace(const Bar& bar) {
    Matrix12 half{};
    for (std::size_t j = 0; j < 12; ++j) { // Its columns are symmetric to its rows.
        half[j] = ToSpace(bar, bar.stiffness[j]);
    }
    Matrix12 out{};
    for (std::size_t j = 0; j < 12; ++j) {
        Vector12 column{};
        for (std::size_t i = 0; i < 12; ++i) {
            column[i] = half[i][j];
        }
        const auto turned = ToSpace(bar, column);
        for (std::size_t i = 0; i < 12; ++i) {
            out[i][j] = turned[i];
        }
    }
    return out;
}

class Solver {
public:
    Solver(const std::vector<FrameNode>& nodes, const std::vector<FrameBar>& bars, const std::vector<FrameLoad>& loads) : nodes_(nodes), given_(bars), loads_(loads) {}

    Result<std::vector<FrameAnswer>> Run() {
        using Answer = Result<std::vector<FrameAnswer>>;
        for (const auto& bar : given_) {
            auto made = bar.from < nodes_.size() && bar.to < nodes_.size() ? BarOf(nodes_, bar) : std::nullopt;
            if (!made || !(bar.section.area > 0.0) || !(bar.e > 0.0)) {
                return Answer::Failure("A bar of the frame has no length or no section.");
            }
            std::vector<Vector12> ends;
            for (const auto& load : loads_) {
                ends.push_back(load.bars.empty() ? Vector12{} : LoadOf(*made, load.bars[bars_.size()]));
            }
            Release(*made, ends);
            bars_.push_back(std::move(*made));
            ends_.push_back(std::move(ends));
        }
        if (const std::string problem = Assemble(); !problem.empty()) {
            return Answer::Failure(problem);
        }
        std::vector<FrameAnswer> out;
        for (std::size_t i = 0; i < loads_.size(); ++i) {
            out.push_back(Solve(i));
        }
        return Answer::Success(std::move(out));
    }

private:
    static constexpr std::size_t kNone = static_cast<std::size_t>(-1);

    [[nodiscard]] std::array<std::size_t, 12> PlacesOf(std::size_t bar) const {
        std::array<std::size_t, 12> out{};
        for (std::size_t i = 0; i < kSix; ++i) {
            out[i] = place_[given_[bar].from * kSix + i];
            out[i + kSix] = place_[given_[bar].to * kSix + i];
        }
        return out;
    }

    /// Turns that no bar holds, as where only hinges meet, are left out.
    void Number(const std::vector<Matrix12>& all) {
        std::vector<double> own(nodes_.size() * kSix, 0.0);
        std::vector<double> most(nodes_.size(), 0.0);
        for (std::size_t bar = 0; bar < all.size(); ++bar) {
            for (std::size_t i = 0; i < 12; ++i) {
                const std::size_t node = i < kSix ? given_[bar].from : given_[bar].to;
                own[node * kSix + i % kSix] += all[bar][i][i];
                most[node] = std::max(most[node], all[bar][i][i]);
            }
        }
        const auto order = OrderOf(nodes_.size(), given_);
        std::vector<std::size_t> sorted(nodes_.size());
        for (std::size_t i = 0; i < nodes_.size(); ++i) {
            sorted[order[i]] = i;
        }
        place_.assign(nodes_.size() * kSix, kNone);
        for (const std::size_t node : sorted) {
            for (std::size_t i = 0; i < kSix; ++i) {
                const std::size_t at = node * kSix + i;
                const bool isLoose = i >= 3 ? own[at] <= 1e-12 * most[node] : most[node] <= 0.0;
                if (!nodes_[node].isHeld[i] && !isLoose) {
                    place_[at] = nodeOf_.size();
                    nodeOf_.push_back(node);
                }
            }
        }
    }

    std::string Assemble() {
        std::vector<Matrix12> all;
        for (const auto& bar : bars_) {
            all.push_back(InSpace(bar));
        }
        Number(all);
        std::vector<std::size_t> first(nodeOf_.size());
        for (std::size_t i = 0; i < first.size(); ++i) {
            first[i] = i;
        }
        for (std::size_t bar = 0; bar < bars_.size(); ++bar) {
            const auto places = PlacesOf(bar);
            const std::size_t low = *std::min_element(places.begin(), places.end());
            for (const std::size_t at : places) {
                if (at != kNone) {
                    first[at] = std::min(first[at], low);
                }
            }
        }
        constexpr double kMost = 6.0e7; // About half a gigabyte
        if (Skyline::SizeFor(first) > kMost) {
            return "The structure has too many beams and columns to be calculated at once.";
        }
        matrix_.emplace(std::move(first));
        for (std::size_t bar = 0; bar < bars_.size(); ++bar) {
            const auto places = PlacesOf(bar);
            for (std::size_t i = 0; i < 12; ++i) {
                for (std::size_t j = 0; j < 12; ++j) {
                    if (places[i] != kNone && places[j] != kNone && places[j] <= places[i]) {
                        matrix_->At(places[i], places[j]) += all[bar][i][j];
                    }
                }
            }
        }
        if (const auto loose = matrix_->Decompose()) {
            const Vec3& p = nodes_[nodeOf_[*loose]].at;
            const auto text = [](double value) {
                std::string digits = std::to_string(std::round(value * 100.0) / 100.0);
                return digits.substr(0, digits.find('.') + 3);
            };
            return "The structure can move freely near X " + text(p.x) + " m, Y " + text(p.y) + " m, Z " + text(p.z) + " m.";
        }
        return {};
    }

    FrameAnswer Solve(std::size_t which) {
        std::vector<double> forces(nodes_.size() * kSix, 0.0);
        for (std::size_t node = 0; node < loads_[which].nodes.size(); ++node) {
            for (std::size_t i = 0; i < kSix; ++i) {
                forces[node * kSix + i] = loads_[which].nodes[node][i];
            }
        }
        for (std::size_t bar = 0; bar < bars_.size(); ++bar) {
            const auto own = ToSpace(bars_[bar], ends_[bar][which]);
            for (std::size_t i = 0; i < 12; ++i) {
                forces[(i < kSix ? given_[bar].from : given_[bar].to) * kSix + i % kSix] += own[i];
            }
        }
        std::vector<double> x(nodeOf_.size(), 0.0);
        for (std::size_t i = 0; i < place_.size(); ++i) {
            if (place_[i] != kNone) {
                x[place_[i]] = forces[i];
            }
        }
        matrix_->Solve(x);

        FrameAnswer out;
        out.moves.resize(nodes_.size());
        out.reactions.resize(nodes_.size());
        for (std::size_t i = 0; i < place_.size(); ++i) {
            out.moves[i / kSix][i % kSix] = place_[i] == kNone ? 0.0 : x[place_[i]];
            out.reactions[i / kSix][i % kSix] = nodes_[i / kSix].isHeld[i % kSix] ? -forces[i] : 0.0;
        }
        for (std::size_t bar = 0; bar < bars_.size(); ++bar) {
            Vector12 moves{};
            for (std::size_t i = 0; i < 12; ++i) {
                moves[i] = out.moves[i < kSix ? given_[bar].from : given_[bar].to][i % kSix];
            }
            moves = ToBar(bars_[bar], moves);
            Vector12 ends{};
            Vector12 pulled{}; // Without the load on the bar, which the reactions have already
            for (std::size_t i = 0; i < 12; ++i) {
                for (std::size_t j = 0; j < 12; ++j) {
                    pulled[i] += bars_[bar].stiffness[i][j] * moves[j];
                }
                ends[i] = pulled[i] - ends_[bar][which][i];
            }
            auto& own = out.bars.emplace_back();
            std::copy(ends.begin(), ends.begin() + 6, own.from.begin());
            std::copy(ends.begin() + 6, ends.end(), own.to.begin());
            const auto back = ToSpace(bars_[bar], pulled);
            for (std::size_t i = 0; i < 12; ++i) {
                const std::size_t node = i < kSix ? given_[bar].from : given_[bar].to;
                if (nodes_[node].isHeld[i % kSix]) {
                    out.reactions[node][i % kSix] += back[i];
                }
            }
        }
        return out;
    }

    const std::vector<FrameNode>& nodes_;
    const std::vector<FrameBar>& given_;
    const std::vector<FrameLoad>& loads_;
    std::vector<Bar> bars_;
    std::vector<std::vector<Vector12>> ends_; // Of each bar for each load
    std::vector<std::size_t> place_;          // Of each movement in the matrix
    std::vector<std::size_t> nodeOf_;
    std::optional<Skyline> matrix_;
};

} // namespace

Result<std::vector<FrameAnswer>> SolveFrame(const std::vector<FrameNode>& nodes, const std::vector<FrameBar>& bars, const std::vector<FrameLoad>& loads) {
    return Solver(nodes, bars, loads).Run();
}

} // namespace spark3d::bim
