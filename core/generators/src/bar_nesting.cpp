#include "spark3d/generators/bar_nesting.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <functional>
#include <limits>
#include <utility>

namespace spark3d::generators {

namespace {

constexpr double kSlack = 1.0e-6;
constexpr int kMostTries = 20000; // For one bar. It rarely gets better after that.

/// How many of each kind of piece are in a bar, by the index of the kind.
using Cuts = std::vector<int>;

/// The pieces of one section, the longest first, and the room for them.
struct Task {
    std::vector<double> lengths;
    std::vector<int> quantities;
    double room = 0.0;  // Of a bar, with one blade more: every piece then takes its length and one blade
    double blade = 0.0;

    [[nodiscard]] double Needed(std::size_t kind) const { return lengths[kind] + blade; }
    [[nodiscard]] double Used(const Cuts& cuts) const {
        double used = 0.0;
        for (std::size_t kind = 0; kind < cuts.size(); ++kind) {
            used += cuts[kind] * Needed(kind);
        }
        return used;
    }
};

std::vector<Cuts> FirstWithRoom(const Task& task) {
    std::vector<Cuts> bars;
    std::vector<double> used;
    for (std::size_t kind = 0; kind < task.lengths.size(); ++kind) {
        std::size_t bar = 0; // Equal pieces never fit into a bar before the last one that took one.
        for (int i = 0; i < task.quantities[kind]; ++i) {
            while (bar < bars.size() && used[bar] + task.Needed(kind) > task.room + kSlack) {
                ++bar;
            }
            if (bar == bars.size()) {
                bars.emplace_back(task.lengths.size(), 0);
                used.push_back(0.0);
            }
            ++bars[bar][kind];
            used[bar] += task.Needed(kind);
        }
    }
    return bars;
}

/// The fullest bar that has the longest piece that is left.
Cuts FullestBar(const Task& task, const std::vector<int>& left, std::size_t longest) {
    Cuts now(left.size(), 0);
    Cuts best;
    double most = -1.0;
    int tries = 0;
    const std::function<void(std::size_t, double)> fill = [&](std::size_t kind, double used) {
        if (used > most + kSlack) {
            most = used;
            best = now;
        }
        if (kind == left.size() || task.room - most <= kSlack || ++tries > kMostTries) {
            return;
        }
        const double each = task.Needed(kind);
        const int fits = std::min(left[kind] - now[kind], static_cast<int>(std::min(1.0e6, std::floor((task.room - used + kSlack) / each))));
        const int before = now[kind];
        for (int count = fits; count >= 0; --count) {
            now[kind] = before + count;
            fill(kind + 1, used + count * each);
        }
        now[kind] = before;
    };
    now[longest] = 1;
    fill(longest, task.Needed(longest));
    return best;
}

std::vector<Cuts> FullestFirst(const Task& task) {
    std::vector<Cuts> bars;
    auto left = task.quantities;
    while (true) {
        const auto longest = std::find_if(left.begin(), left.end(), [](int count) { return count > 0; });
        if (longest == left.end()) {
            return bars;
        }
        const Cuts bar = FullestBar(task, left, static_cast<std::size_t>(longest - left.begin()));
        int times = std::numeric_limits<int>::max(); // The same bar again, as long as there are enough pieces for it
        for (std::size_t kind = 0; kind < bar.size(); ++kind) {
            if (bar[kind] > 0) {
                times = std::min(times, left[kind] / bar[kind]);
            }
        }
        for (std::size_t kind = 0; kind < bar.size(); ++kind) {
            left[kind] -= times * bar[kind];
        }
        bars.insert(bars.end(), static_cast<std::size_t>(times), bar);
    }
}

double LongestRest(const Task& task, const std::vector<Cuts>& bars) {
    double longest = 0.0;
    for (const auto& bar : bars) {
        longest = std::max(longest, task.room - task.Used(bar));
    }
    return longest;
}

/// The same pieces once, with how many there are, the longest first.
std::vector<BarPiece> Joined(std::vector<BarPiece> pieces) {
    std::stable_sort(pieces.begin(), pieces.end(), [](const BarPiece& a, const BarPiece& b) { return a.length > b.length; });
    std::vector<BarPiece> out;
    for (auto& piece : pieces) {
        if (!out.empty() && out.back().item == piece.item && std::abs(out.back().length - piece.length) < kSlack) {
            out.back().quantity += piece.quantity;
        } else {
            out.push_back(std::move(piece));
        }
    }
    return out;
}

void NestSection(const std::vector<BarPiece>& pieces, double length, const BarStock& stock, std::vector<StockBar>& out) {
    Task task;
    task.blade = std::max(0.0, stock.blade);
    const double usable = length - (stock.trim > 0.0 ? stock.trim + task.blade : 0.0);
    // Nothing is sawn off behind a piece that ends where the bar ends.
    task.room = usable + task.blade;
    for (const auto& piece : pieces) {
        task.lengths.push_back(piece.length);
        task.quantities.push_back(piece.quantity);
    }
    auto bars = FirstWithRoom(task);
    if (auto other = FullestFirst(task); other.size() < bars.size() || (other.size() == bars.size() && LongestRest(task, other) > LongestRest(task, bars) + kSlack)) {
        bars = std::move(other);
    }
    std::stable_sort(bars.begin(), bars.end(), [&](const Cuts& a, const Cuts& b) {
        const double usedA = task.Used(a);
        const double usedB = task.Used(b);
        return std::abs(usedA - usedB) > kSlack ? usedA > usedB : a > b;
    });
    for (std::size_t i = 0; i < bars.size();) {
        std::size_t next = i + 1;
        while (next < bars.size() && bars[next] == bars[i]) {
            ++next;
        }
        StockBar bar{pieces.front().section, length, static_cast<int>(next - i), {}, std::max(0.0, usable - task.Used(bars[i]))};
        for (std::size_t kind = 0; kind < pieces.size(); ++kind) {
            if (bars[i][kind] > 0) {
                bar.pieces.push_back(pieces[kind]);
                bar.pieces.back().quantity = bars[i][kind];
            }
        }
        out.push_back(std::move(bar));
        i = next;
    }
}

} // namespace

double BarStock::LengthOf(const std::string& section) const {
    const auto own = lengths.find(section);
    return own == lengths.end() ? length : own->second;
}

int BarPlan::CountOf(const std::string& section) const {
    int count = 0;
    for (const auto& bar : bars) {
        count += bar.section == section ? bar.count : 0;
    }
    return count;
}

BarPlan NestBars(const std::vector<BarPiece>& pieces, const BarStock& stock) {
    BarPlan plan;
    std::map<std::string, std::vector<BarPiece>> sections;
    const double trim = stock.trim > 0.0 ? stock.trim + std::max(0.0, stock.blade) : 0.0;
    for (const auto& piece : pieces) {
        if (piece.length <= 0.0 || piece.quantity <= 0) {
            continue;
        }
        if (piece.length > stock.LengthOf(piece.section) - trim + kSlack) {
            plan.tooLong.push_back(piece);
        } else {
            sections[piece.section].push_back(piece);
        }
    }
    for (auto& [section, some] : sections) {
        NestSection(Joined(std::move(some)), stock.LengthOf(section), stock, plan.bars);
    }
    return plan;
}

} // namespace spark3d::generators
