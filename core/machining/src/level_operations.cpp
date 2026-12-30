#include "mill_operations.hpp"

#include "free_region.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>

namespace spark3d::machining {

namespace {

constexpr double kSmooth = 0.002; // How far lines may leave the exact way
const char* const kTooNarrow = "Some places are too narrow for the tool to go down into them, and stay as they are.";

/// Goes to the way straight at this height when that is short and free, or else above the block
void GoTo(const Points& way, const FreeRegion& region, const Tool& tool, Planning& plan) {
    auto& maker = plan.maker;
    if (way.size() < 2) {
        return;
    }
    const auto& here = maker.Here();
    const auto& there = way.front();
    const bool isNear = !maker.IsUp() && std::abs(here.z - there.z) < 1.0e-9 &&
                        std::hypot(there.x - here.x, there.y - here.y) < 2.0 * tool.diameter;
    if (isNear && region.IsFree(here, there)) {
        maker.GoOn(way);
    } else if (!maker.Follow(way)) {
        plan.notes.insert(kTooNarrow);
    }
}

struct Stretch {
    Points way; // Two points
    bool isDone = false;
};
using Row = std::vector<Stretch>;

/// The rows of one level, each cut into the stretches where the tool can be and there is something to cut
std::vector<Row> RowsAt(double height, const Operation& operation, const Tool& tool, const FreeRegion& region,
                        const Planning& plan) {
    const auto& grid = plan.task.stock.grid;
    const double inset = tool.Radius() - operation.stepover;
    const double front = grid.front - inset;
    const double back = grid.front + grid.rows * grid.stepY + inset;
    const double out = tool.Radius() + 0.5;
    const double left = grid.left - out;
    const double right = grid.left + grid.columns * grid.stepX + out;
    const int count = back > front ? static_cast<int>(std::ceil((back - front) / operation.stepover)) : 0;
    std::vector<Row> rows;
    for (int i = 0; i <= count; ++i) {
        const double y = count == 0 ? (front + back) / 2.0 : front + (back - front) * i / count;
        auto& row = rows.emplace_back();
        for (const auto& stretch : region.StretchesAt(height, y, left, right)) {
            Points way{{stretch.u, y, height}, {stretch.v, y, height}};
            if (plan.maker.Touches(way)) {
                row.push_back({std::move(way), false});
            }
        }
    }
    return rows;
}

/// The next stretch from here in this row, in the direction that begins closer. Nothing when it cannot be reached.
Stretch* NextIn(Row& row, const FreeRegion& region, const PathMaker& maker, double farthest) {
    for (auto& stretch : row) {
        if (stretch.isDone) {
            continue;
        }
        const auto& here = maker.Here();
        if (std::abs(stretch.way[1].x - here.x) < std::abs(stretch.way[0].x - here.x)) {
            std::swap(stretch.way[0], stretch.way[1]);
        }
        const auto& start = stretch.way[0];
        if (std::hypot(start.x - here.x, start.y - here.y) <= farthest && region.IsFree(here, start)) {
            return &stretch;
        }
    }
    return nullptr;
}

void ClearRows(std::vector<Row>& rows, const FreeRegion& region, const Tool& tool, Planning& plan) {
    for (std::size_t first = 0; first < rows.size(); ++first) {
        for (auto& start : rows[first]) {
            if (start.isDone) {
                continue;
            }
            start.isDone = true;
            if (!plan.maker.Follow(start.way)) {
                continue; // The way around the part comes here afterwards
            }
            for (std::size_t row = first + 1; row < rows.size(); ++row) {
                auto* next = NextIn(rows[row], region, plan.maker, 2.0 * tool.diameter);
                if (next == nullptr) {
                    break;
                }
                next->isDone = true;
                plan.maker.GoOn(next->way);
            }
        }
    }
}

/// The lines around the part in an order with short ways between them
void GoAround(std::vector<Points> lines, const FreeRegion& region, const Tool& tool, Planning& plan) {
    while (!lines.empty() && !plan.maker.IsCanceled()) {
        const auto here = plan.maker.Here();
        const auto away = [&](const Points& line) {
            double least = std::hypot(line.front().x - here.x, line.front().y - here.y);
            for (const auto& p : line) {
                least = std::min(least, std::hypot(p.x - here.x, p.y - here.y));
            }
            return least;
        };
        std::size_t best = 0;
        double least = away(lines[0]);
        for (std::size_t i = 1; i < lines.size(); ++i) {
            if (const double other = away(lines[i]); other < least) {
                least = other;
                best = i;
            }
        }
        Points line = std::move(lines[best]);
        lines.erase(lines.begin() + static_cast<std::ptrdiff_t>(best));
        const bool isClosed = std::hypot(line.back().x - line.front().x, line.back().y - line.front().y) < 1.0e-9;
        GoTo(Simplified(isClosed ? StartingNear(line, here) : line, kSmooth), region, tool, plan);
    }
}

/// The parts of a closed line that run along steep walls
class SteepParts {
public:
    SteepParts(const DropCutter& cutter, double stepdown, double steepFrom)
        : cutter_(cutter), stepdown_(stepdown), beside_(stepdown / std::tan(steepFrom * std::numbers::pi / 180.0)) {}

    [[nodiscard]] std::vector<Points> Of(const Points& loop) const {
        const std::size_t count = loop.size() - 1;
        std::vector<bool> isSteep(count);
        for (std::size_t i = 0; i < count; ++i) {
            isSteep[i] = IsSteep(loop[(i + count - 1) % count], loop[i], loop[(i + 1) % count]);
        }
        Spread(isSteep);
        const auto flat = std::find(isSteep.begin(), isSteep.end(), false);
        if (flat == isSteep.end()) {
            return {loop};
        }
        std::vector<Points> out;
        const auto start = static_cast<std::size_t>(flat - isSteep.begin());
        bool isOpen = false;
        for (std::size_t i = 1; i <= count; ++i) {
            const std::size_t at = (start + i) % count;
            if (isSteep[at] && !isOpen) {
                out.emplace_back();
            }
            isOpen = isSteep[at];
            if (isOpen) {
                out.back().push_back(loop[at]);
            }
        }
        std::erase_if(out, [](const Points& line) { return line.size() < 2; });
        return out;
    }

private:
    [[nodiscard]] bool IsSteep(const kernel::Vec3& before, const kernel::Vec3& p, const kernel::Vec3& after) const {
        const double dx = after.x - before.x;
        const double dy = after.y - before.y;
        const double length = std::hypot(dx, dy);
        if (length < 1.0e-9) {
            return true;
        }
        const double nx = -dy / length * beside_; // Away from the part, which is on the right
        const double ny = dx / length * beside_;
        return cutter_.TipAt(p.x + nx, p.y + ny) <= p.z - stepdown_ * 0.98 ||
               cutter_.TipAt(p.x - nx, p.y - ny) >= p.z + stepdown_ * 0.98;
    }

    /// Some more on both sides, so that no gap stays where the slope changes
    static void Spread(std::vector<bool>& isSteep) {
        const auto before = isSteep;
        const std::size_t count = isSteep.size();
        constexpr std::size_t kMore = 5;
        for (std::size_t i = 0; i < count; ++i) {
            for (std::size_t j = 0; before[i] && j <= 2 * kMore; ++j) {
                isSteep[(i + count * (kMore / count + 1) + j - kMore) % count] = true;
            }
        }
    }

    const DropCutter& cutter_;
    double stepdown_;
    double beside_;
};

} // namespace

void PlanRoughing(const Operation& operation, const Tool& tool, Planning& plan) {
    const DropCutter cutter(plan.task.part, tool, operation.allowance);
    const FreeRegion region(cutter, Grown(plan.area, tool.Radius() + operation.allowance + 1.0), StepFor(tool));
    const double top = plan.maker.Highest();
    if (!(top > plan.task.floor + 0.01)) {
        return;
    }
    for (const double height : LevelsOf(plan.task.part, top, plan.task.floor, operation.stepdown, operation.allowance)) {
        if (plan.maker.IsCanceled()) {
            return;
        }
        auto rows = RowsAt(height, operation, tool, region, plan);
        ClearRows(rows, region, tool, plan);
        plan.maker.Update();
        auto lines = region.LinesAt(height);
        std::erase_if(lines, [&](const Points& line) { return !plan.maker.Touches(line); });
        GoAround(std::move(lines), region, tool, plan);
        plan.maker.Update();
    }
}

void PlanWaterline(const Operation& operation, const Tool& tool, Planning& plan) {
    const DropCutter cutter(plan.task.part, tool, operation.allowance);
    const FreeRegion region(cutter, Grown(plan.area, tool.Radius() + operation.allowance + 1.0), StepFor(tool));
    const SteepParts steep(cutter, operation.stepdown, operation.steepFrom);
    double top = plan.task.floor;
    for (const auto& p : plan.task.part.points) {
        top = std::max(top, p.z);
    }
    top += operation.allowance;
    if (!(top > plan.task.floor + 0.01)) {
        return;
    }
    for (const double height : LevelsOf(plan.task.part, top, plan.task.floor, operation.stepdown, operation.allowance)) {
        if (plan.maker.IsCanceled()) {
            return;
        }
        std::vector<Points> lines;
        for (const auto& loop : region.LinesAt(height)) {
            for (auto& line : steep.Of(loop)) {
                lines.push_back(std::move(line));
            }
        }
        std::erase_if(lines, [&](const Points& line) { return !plan.maker.Touches(line); });
        GoAround(std::move(lines), region, tool, plan);
        plan.maker.Update();
    }
}

} // namespace spark3d::machining
