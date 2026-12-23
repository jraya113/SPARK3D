#include "spark3d/generators/harness_layout.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <numbers>
#include <optional>
#include <set>
#include <utility>

namespace spark3d::generators {

namespace {

using kernel::Vec2;

constexpr double kDegree = std::numbers::pi / 180.0;
constexpr int kStep = 15; // Between the directions that a branch can take, in degrees

Vec2 Along(const Vec2& from, int degrees, double length) {
    // Exact for level and upright lines
    const double u = degrees % 180 == 90 || degrees % 180 == -90 ? 0.0 : std::cos(degrees * kDegree);
    const double v = degrees % 180 == 0 ? 0.0 : std::sin(degrees * kDegree);
    return {from.u + length * u, from.v + length * v};
}

double Cross(const Vec2& a, const Vec2& b, const Vec2& c) {
    return (b.u - a.u) * (c.v - a.v) - (b.v - a.v) * (c.u - a.u);
}

double ToSegment(const Vec2& p, const Vec2& a, const Vec2& b) {
    const double du = b.u - a.u;
    const double dv = b.v - a.v;
    const double square = du * du + dv * dv;
    const double t = square > 0.0 ? std::clamp(((p.u - a.u) * du + (p.v - a.v) * dv) / square, 0.0, 1.0) : 0.0;
    return std::hypot(p.u - a.u - t * du, p.v - a.v - t * dv);
}

double Distance(const std::pair<Vec2, Vec2>& a, const std::pair<Vec2, Vec2>& b) {
    if (Cross(a.first, a.second, b.first) * Cross(a.first, a.second, b.second) < 0.0 &&
        Cross(b.first, b.second, a.first) * Cross(b.first, b.second, a.second) < 0.0) {
        return 0.0;
    }
    return std::min({ToSegment(a.first, b.first, b.second), ToSegment(a.second, b.first, b.second),
                     ToSegment(b.first, a.first, a.second), ToSegment(b.second, a.first, a.second)});
}

/// The smaller angle between two directions, in degrees.
int Turn(int a, int b) {
    const int turn = std::abs(a - b) % 360;
    return std::min(turn, 360 - turn);
}

class Layout {
public:
    explicit Layout(const std::vector<HarnessRun>& runs)
        : runs_(runs) {
        for (std::size_t r = 0; r < runs.size(); ++r) {
            at_[runs[r].first].push_back(r);
            at_[runs[r].last].push_back(r);
        }
    }

    kernel::Result<FlatHarness> Make() {
        using Out = kernel::Result<FlatHarness>;
        double bottom = 0.0;
        while (true) {
            const auto start = std::find_if(at_.begin(), at_.end(), [&](const auto& node) { return !placed_.contains(node.first); });
            if (start == at_.end()) {
                break;
            }
            const auto group = Group(start->first);
            if (!group) {
                return Out::Failure("A cable that forms a ring cannot be laid flat");
            }
            const std::size_t left = Farthest(start->first).first;
            const auto [right, length] = Farthest(left);
            const std::size_t first = flat_.runs.size();
            room_ = 0.15 * length;
            placed_[left] = {0.0, 0.0};
            const auto trunk = Way(left, right);
            std::size_t node = left;
            for (const std::size_t r : trunk) { // All of it first, so that branches keep away from it
                node = Place(r, node, 0);
            }
            node = left;
            for (const std::size_t r : trunk) {
                node = Other(r, node);
                Branches(node, 0);
            }
            // Below what is there already
            double high = 0.0;
            double low = 0.0;
            for (std::size_t i = first; i < flat_.runs.size(); ++i) {
                high = std::max({high, flat_.runs[i].from.v, flat_.runs[i].to.v});
                low = std::min({low, flat_.runs[i].from.v, flat_.runs[i].to.v});
            }
            const double shift = first == 0 ? 0.0 : bottom - high - std::max(50.0, room_);
            for (std::size_t i = first; i < flat_.runs.size(); ++i) {
                flat_.runs[i].from.v += shift;
                flat_.runs[i].to.v += shift;
            }
            for (const std::size_t n : *group) {
                placed_[n].v += shift;
            }
            bottom = low + shift;
            lines_.clear();
        }
        Finish();
        return Out::Success(std::move(flat_));
    }

private:
    [[nodiscard]] std::size_t Other(std::size_t run, std::size_t node) const {
        return runs_[run].first == node ? runs_[run].last : runs_[run].first;
    }

    /// All nodes that hang together with this one. Nothing when they form a ring.
    [[nodiscard]] std::optional<std::set<std::size_t>> Group(std::size_t start) const {
        std::set<std::size_t> nodes{start};
        std::set<std::size_t> used;
        std::vector<std::size_t> open{start};
        while (!open.empty()) {
            const std::size_t node = open.back();
            open.pop_back();
            for (const std::size_t r : at_.at(node)) {
                if (!used.insert(r).second) {
                    continue;
                }
                if (!nodes.insert(Other(r, node)).second) {
                    return std::nullopt;
                }
                open.push_back(Other(r, node));
            }
        }
        return nodes;
    }

    /// The node that is farthest from this one, without going through `by`, and how far it is.
    [[nodiscard]] std::pair<std::size_t, double> Farthest(std::size_t node, std::optional<std::size_t> by = std::nullopt) const {
        std::pair<std::size_t, double> best{node, 0.0};
        for (const std::size_t r : at_.at(node)) {
            if (r != by) {
                const auto beyond = Farthest(Other(r, node), r);
                if (beyond.second + runs_[r].length > best.second) {
                    best = {beyond.first, beyond.second + runs_[r].length};
                }
            }
        }
        return best;
    }

    [[nodiscard]] std::vector<std::size_t> Way(std::size_t from, std::size_t to, std::optional<std::size_t> by = std::nullopt) const {
        for (const std::size_t r : at_.at(from)) {
            if (r == by) {
                continue;
            }
            const std::size_t next = Other(r, from);
            auto rest = next == to ? std::vector<std::size_t>{} : Way(next, to, r);
            if (next == to || !rest.empty()) {
                rest.insert(rest.begin(), r);
                return rest;
            }
        }
        return {};
    }

    std::size_t Place(std::size_t run, std::size_t node, int degrees) {
        const Vec2 from = placed_.at(node);
        const Vec2 to = Along(from, degrees, runs_[run].length);
        const std::size_t other = Other(run, node);
        placed_[other] = to;
        done_.insert(run);
        lines_.push_back({from, to});
        directions_[node].push_back(degrees);
        directions_[other].push_back(degrees + 180);
        flat_.runs.push_back({from, to, runs_[run].length, runs_[run].diameter, runs_[run].wires});
        nodes_.push_back({node, other});
        return other;
    }

    /// `ahead` is the direction in which the cable comes to this node.
    void Branches(std::size_t node, int ahead) {
        std::vector<std::pair<double, std::size_t>> open; // The longest one first, because it needs most room
        for (const std::size_t r : at_.at(node)) {
            if (!done_.contains(r)) {
                open.push_back({-runs_[r].length - Farthest(Other(r, node), r).second, r});
            }
        }
        std::sort(open.begin(), open.end());
        for (const auto& [reach, r] : open) {
            const int degrees = Best(node, ahead, -reach);
            Branches(Place(r, node, degrees), degrees);
        }
    }

    [[nodiscard]] int Best(std::size_t node, int ahead, double reach) const {
        const Vec2 from = placed_.at(node);
        int best = ahead + 90;
        double most = -std::numeric_limits<double>::max();
        for (int turn = -180 + kStep; turn < 180; turn += kStep) {
            const int degrees = ahead + turn;
            const auto& taken = directions_.at(node);
            const auto nearest = std::min_element(taken.begin(), taken.end(), [&](int a, int b) { return Turn(a, degrees) < Turn(b, degrees); });
            const int gap = Turn(*nearest, degrees);
            if (gap < 2 * kStep) {
                continue;
            }
            // From a little way out, because all of them touch at the node
            const std::pair line{Along(from, degrees, std::min(0.5 * reach, room_)), Along(from, degrees, reach)};
            double free = room_;
            for (const auto& other : lines_) {
                free = std::min(free, Distance(line, other));
            }
            const double score = 10.0 * free / room_ + std::min(gap, 90) / 90.0 + (degrees % 90 == 0 ? 0.5 : degrees % 45 == 0 ? 0.2 : 0.0) +
                                 (turn > 0 ? 0.01 : 0.0);
            if (score > most) {
                most = score;
                best = degrees;
            }
        }
        return best;
    }

    void Finish() {
        std::map<std::size_t, std::size_t> uses;
        for (const auto& [a, b] : nodes_) {
            ++uses[a];
            ++uses[b];
        }
        for (std::size_t i = 0; i < flat_.runs.size(); ++i) {
            const auto& run = flat_.runs[i];
            for (const bool atStart : {true, false}) {
                const std::size_t node = atStart ? nodes_[i].first : nodes_[i].second;
                const auto& source = std::find_if(runs_.begin(), runs_.end(), [&](const HarnessRun& r) { return r.first == node || r.last == node; });
                const int end = source->first == node ? source->firstEnd : source->lastEnd;
                if (uses[node] == 1 && end >= 0) {
                    const Vec2 at = atStart ? run.from : run.to;
                    const Vec2 other = atStart ? run.to : run.from;
                    const double length = std::max(1.0e-9, std::hypot(at.u - other.u, at.v - other.v));
                    flat_.ends.push_back({end, at, {(at.u - other.u) / length, (at.v - other.v) / length}});
                }
            }
        }
        std::sort(flat_.ends.begin(), flat_.ends.end(), [](const FlatEnd& a, const FlatEnd& b) { return a.end < b.end; });
        if (!flat_.runs.empty()) {
            flat_.low = flat_.high = flat_.runs.front().from;
        }
        for (const auto& run : flat_.runs) {
            for (const auto& p : {run.from, run.to}) {
                flat_.low = {std::min(flat_.low.u, p.u), std::min(flat_.low.v, p.v)};
                flat_.high = {std::max(flat_.high.u, p.u), std::max(flat_.high.v, p.v)};
            }
        }
    }

    const std::vector<HarnessRun>& runs_;
    std::map<std::size_t, std::vector<std::size_t>> at_; // Runs by node
    std::map<std::size_t, Vec2> placed_;
    std::map<std::size_t, std::vector<int>> directions_;
    std::set<std::size_t> done_;
    std::vector<std::pair<Vec2, Vec2>> lines_; // Of the group that is being laid
    std::vector<std::pair<std::size_t, std::size_t>> nodes_; // Of flat_.runs
    double room_ = 0.0; // Wanted between two pieces
    FlatHarness flat_;
};

} // namespace

kernel::Result<FlatHarness> LayFlat(const std::vector<HarnessRun>& runs) {
    if (runs.empty()) {
        return kernel::Result<FlatHarness>::Failure("The cable has no wires");
    }
    return Layout(runs).Make();
}

} // namespace spark3d::generators
