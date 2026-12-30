#include "mill_operations.hpp"

#include "drop_cutter.hpp"
#include "in_parts.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spark3d::machining {

namespace {

constexpr double kFine = 0.003; // How far lines may leave the exact way
constexpr double kLeast = 0.01; // Places closer than this count as a step straight up or down

/// Follows the part with the tip of the tool
class Tracer {
public:
    Tracer(const DropCutter& cutter, double floor, double step) : cutter_(cutter), floor_(floor), step_(step) {}

    /// The ways from a to b over the part. There is a gap where the tool does not meet it.
    [[nodiscard]] std::vector<Points> Along(const kernel::Vec2& a, const kernel::Vec2& b) const {
        std::vector<Points> out;
        const double length = std::hypot(b.u - a.u, b.v - a.v);
        const int count = std::max(static_cast<int>(std::ceil(length / step_)), 1);
        bool wasOn = false;
        kernel::Vec3 last{};
        for (int i = 0; i <= count; ++i) {
            const double part = static_cast<double>(i) / count;
            const double x = a.u + (b.u - a.u) * part;
            const double y = a.v + (b.v - a.v) * part;
            const double tip = cutter_.TipAt(x, y);
            const bool isOn = std::isfinite(tip);
            const kernel::Vec3 here{x, y, std::max(tip, floor_)};
            if (isOn && wasOn) {
                Refine(last, here, out.back());
            } else if (isOn) {
                out.push_back({here});
            }
            wasOn = isOn;
            last = here;
        }
        for (auto& line : out) {
            line = Simplified(line, kFine);
        }
        std::erase_if(out, [](const Points& line) { return line.size() < 2; });
        return out;
    }

private:
    void Refine(const kernel::Vec3& a, const kernel::Vec3& b, Points& out) const {
        const double length = std::hypot(b.x - a.x, b.y - a.y);
        const double x = (a.x + b.x) / 2.0;
        const double y = (a.y + b.y) / 2.0;
        const kernel::Vec3 middle{x, y, std::max(cutter_.TipAt(x, y), floor_)};
        if (std::abs(middle.z - (a.z + b.z) / 2.0) > kFine && length > kLeast) {
            Refine(a, middle, out);
            Refine(middle, b, out);
            return;
        }
        if (length <= kLeast && std::abs(b.z - a.z) > 2.0 * length) { // Around the corner, not through it
            out.push_back(b.z > a.z ? kernel::Vec3{a.x, a.y, b.z} : kernel::Vec3{b.x, b.y, a.z});
        }
        out.push_back(b);
    }

    const DropCutter& cutter_;
    double floor_;
    double step_;
};

/// The ends of the lines side by side that cover the area
std::vector<std::pair<kernel::Vec2, kernel::Vec2>> LinesOver(const kernel::BoundingBox& area, double degrees, double stepover) {
    const double angle = degrees * std::numbers::pi / 180.0;
    const kernel::Vec2 along{std::cos(angle), std::sin(angle)};
    const kernel::Vec2 middle{(area.min.x + area.max.x) / 2.0, (area.min.y + area.max.y) / 2.0};
    const double halfX = area.SizeX() / 2.0;
    const double halfY = area.SizeY() / 2.0;
    const double reach = std::abs(along.u) * halfX + std::abs(along.v) * halfY;
    const double side = std::abs(along.v) * halfX + std::abs(along.u) * halfY;
    const int count = std::max(static_cast<int>(std::ceil(2.0 * side / stepover)), 1);
    std::vector<std::pair<kernel::Vec2, kernel::Vec2>> out;
    for (int i = 0; i <= count; ++i) {
        const double off = -side + 2.0 * side * i / count;
        const kernel::Vec2 at{middle.u - along.v * off, middle.v + along.u * off};
        out.push_back({{at.u - along.u * reach, at.v - along.v * reach}, {at.u + along.u * reach, at.v + along.v * reach}});
    }
    return out;
}

/// Along the part to the next line when that is short, or above the block
void GoTo(const Points& line, const Tracer& tracer, double farthest, Planning& plan) {
    auto& maker = plan.maker;
    if (!maker.IsUp()) {
        const auto here = maker.Here();
        const auto& there = line.front();
        if (std::hypot(there.x - here.x, there.y - here.y) <= farthest) {
            const auto link = tracer.Along({here.x, here.y}, {there.x, there.y});
            // The link must be whole
            if (link.size() == 1 && std::hypot(link[0].front().x - here.x, link[0].front().y - here.y) < 1.0e-9 &&
                std::hypot(link[0].back().x - there.x, link[0].back().y - there.y) < 1.0e-9) {
                maker.GoOn(link[0]);
                maker.GoOn(line);
                return;
            }
        }
    }
    if (!maker.Follow(line)) {
        plan.notes.insert("Some places are too narrow for the tool to go down into them, and stay as they are.");
    }
}

} // namespace

void PlanRaster(const Operation& operation, const Tool& tool, Planning& plan) {
    const DropCutter cutter(plan.task.part, tool, operation.allowance);
    const Tracer tracer(cutter, plan.task.floor, StepFor(tool));
    kernel::BoundingBox part{plan.task.part.points.front(), plan.task.part.points.front()};
    for (const auto& p : plan.task.part.points) {
        part.min = {std::min(part.min.x, p.x), std::min(part.min.y, p.y), 0.0};
        part.max = {std::max(part.max.x, p.x), std::max(part.max.y, p.y), 0.0};
    }
    // The tool goes on until it has passed the edge of the part
    const auto ends = LinesOver(Grown(part, tool.Radius() + operation.allowance), operation.angle, operation.stepover);
    std::vector<std::vector<Points>> lines(ends.size());
    ForEach(ends.size(), [&](std::size_t i) {
        if (!plan.maker.IsCanceled()) {
            const bool isBack = i % 2 == 1;
            lines[i] = tracer.Along(isBack ? ends[i].second : ends[i].first, isBack ? ends[i].first : ends[i].second);
        }
    });
    for (const auto& row : lines) {
        for (const auto& line : row) {
            if (plan.maker.IsCanceled()) {
                return;
            }
            GoTo(line, tracer, 4.0 * operation.stepover, plan);
        }
    }
}

} // namespace spark3d::machining
