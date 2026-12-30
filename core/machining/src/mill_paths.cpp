#include "spark3d/machining/mill_paths.hpp"

#include "mill_operations.hpp"

#include <algorithm>
#include <cmath>
#include <map>

namespace spark3d::machining {

namespace {

constexpr std::size_t kMostMotions = 3'000'000;

kernel::BoundingBox AreaOf(const MillTask& task) {
    const auto& grid = task.stock.grid;
    kernel::BoundingBox area{{grid.left, grid.front, task.floor},
                             {grid.left + grid.columns * grid.stepX, grid.front + grid.rows * grid.stepY, task.floor}};
    for (const auto& p : task.part.points) {
        area.min = {std::min(area.min.x, p.x), std::min(area.min.y, p.y), std::min(area.min.z, p.z)};
        area.max = {std::max(area.max.x, p.x), std::max(area.max.y, p.y), std::max(area.max.z, p.z)};
    }
    return area;
}

const Tool* FindTool(const std::vector<Tool>& tools, int number) {
    const auto found = std::find_if(tools.begin(), tools.end(), [&](const Tool& tool) { return tool.number == number; });
    return found == tools.end() ? nullptr : &*found;
}

std::string ProblemOf(const MillTask& task, const kernel::BoundingBox& area) {
    if (task.part.corners.empty()) {
        return "There is no part to mill.";
    }
    if (task.stock.grid.Count() == 0 || task.stock.top.size() != task.stock.grid.Count()) {
        return "There is no block to mill the part from.";
    }
    const double size = std::hypot(area.SizeX(), area.SizeY());
    const bool hasAny = std::any_of(task.operations.begin(), task.operations.end(), [](const Operation& o) { return o.active; });
    if (!hasAny) {
        return "There is no operation to run.";
    }
    for (std::size_t i = 0; i < task.operations.size(); ++i) {
        const auto& operation = task.operations[i];
        if (!operation.active) {
            continue;
        }
        const std::string name = "Operation " + std::to_string(i + 1) + ": ";
        const auto* tool = FindTool(task.tools, operation.tool);
        if (tool == nullptr) {
            return name + "its tool does not exist.";
        }
        if (auto problem = machining::ProblemOf(operation, *tool); !problem.empty()) {
            return name + problem;
        }
        const bool hasLines = operation.kind != OperationKind::Waterline;
        const bool hasLevels = operation.kind != OperationKind::Raster;
        if ((hasLines && size / operation.stepover > 20'000.0) ||
            (hasLevels && (area.max.z - task.floor) / operation.stepdown > 5'000.0)) {
            return name + "its steps are too small for a part of this size.";
        }
    }
    return {};
}

} // namespace

std::string ProblemOf(const Operation& operation, const Tool& tool) {
    if (auto problem = ProblemOf(tool); !problem.empty()) {
        return problem;
    }
    const auto good = [](double value) { return std::isfinite(value) && value > 0.0; };
    if (operation.kind != OperationKind::Waterline && !(good(operation.stepover) && operation.stepover <= tool.diameter)) {
        return "The stepover must be more than 0 and at most the diameter of the tool.";
    }
    if (operation.kind != OperationKind::Raster && !(good(operation.stepdown) && operation.stepdown <= tool.cutLength)) {
        return "The stepdown must be more than 0 and at most the length of the cutting edges.";
    }
    if (!std::isfinite(operation.allowance) || operation.allowance < 0.0 || operation.allowance > 100.0) {
        return "The allowance must be between 0 and 100 mm.";
    }
    if (!std::isfinite(operation.angle) || !(operation.steepFrom >= 1.0 && operation.steepFrom <= 89.0)) {
        return "The angle of steep walls must be between 1 and 89 degrees.";
    }
    if (!good(operation.feed) || !good(operation.plunge) || !good(operation.spindle)) {
        return "The feeds and the spindle speed must be more than 0.";
    }
    return {};
}

std::vector<double> LevelsOf(const kernel::Triangles& part, double top, double floor, double stepdown, double allowance) {
    std::map<long, double> flats; // Area of the level faces at each height, in thousandths of a mm
    for (const auto& c : part.corners) {
        const auto& a = part.points[c[0]];
        const auto& b = part.points[c[1]];
        const auto& d = part.points[c[2]];
        const double area = ((b.x - a.x) * (d.y - a.y) - (b.y - a.y) * (d.x - a.x)) / 2.0;
        if (area > 0.0 && std::max({a.z, b.z, d.z}) - std::min({a.z, b.z, d.z}) < 1.0e-5) {
            flats[std::lround((a.z + allowance) * 1000.0)] += area;
        }
    }
    std::vector<double> stops;
    for (auto flat = flats.rbegin(); flat != flats.rend(); ++flat) {
        const double height = static_cast<double>(flat->first) / 1000.0;
        if (flat->second > 1.0 && height < top - 0.05 && height > floor + 0.05 &&
            (stops.empty() || height < stops.back() - 0.05)) {
            stops.push_back(height);
        }
    }
    stops.push_back(floor);
    std::vector<double> levels;
    double from = top;
    for (const double stop : stops) {
        const int count = std::max(static_cast<int>(std::ceil((from - stop) / stepdown - 1.0e-6)), 1);
        for (int i = 1; i <= count; ++i) {
            levels.push_back(from + (stop - from) * i / count);
        }
        from = stop;
    }
    return levels;
}

kernel::BoundingBox Grown(const kernel::BoundingBox& area, double by) {
    return {{area.min.x - by, area.min.y - by, area.min.z}, {area.max.x + by, area.max.y + by, area.max.z}};
}

double StepFor(const Tool& tool) {
    return std::clamp(tool.diameter / 20.0, 0.05, 0.4);
}

MillPaths MakeMillPaths(const MillTask& task, const std::atomic<bool>* cancel) {
    MillPaths out;
    const auto area = AreaOf(task);
    out.problem = ProblemOf(task, area);
    if (!out.problem.empty()) {
        return out;
    }
    PathMaker maker(task, cancel);
    Planning plan{task, maker, area, {}};
    for (std::size_t i = 0; i < task.operations.size() && !maker.IsCanceled(); ++i) {
        const auto& operation = task.operations[i];
        if (!operation.active) {
            continue;
        }
        const auto& tool = *FindTool(task.tools, operation.tool);
        maker.Begin(operation, tool);
        switch (operation.kind) {
        case OperationKind::Roughing:
            PlanRoughing(operation, tool, plan);
            break;
        case OperationKind::Waterline:
            PlanWaterline(operation, tool, plan);
            break;
        case OperationKind::Raster:
            PlanRaster(operation, tool, plan);
            break;
        }
        auto motions = maker.End();
        if (maker.IsTooShort()) {
            plan.notes.insert("Tool " + std::to_string(tool.number) +
                              " does not stick out far enough of its holder to go everywhere, so some material stays.");
        }
        if (motions.empty()) {
            plan.notes.insert("Operation " + std::to_string(i + 1) + " has nothing to cut.");
        } else {
            out.paths.push_back({i, std::move(motions)});
        }
        if (maker.Count() > kMostMotions) {
            out.problem = "The program gets too long. Use larger steps.";
            break;
        }
    }
    out.notes.assign(plan.notes.begin(), plan.notes.end());
    return out;
}

} // namespace spark3d::machining
