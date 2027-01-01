#include "part_shape.hpp"
#include "structure_model.hpp"

#include "spark3d/bim/part_amounts.hpp"
#include "spark3d/bim/part_form.hpp"
#include "spark3d/constants/physical_constants.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace spark3d::bim {

namespace {

constexpr double kGravity = constants::kRoundedGravity;

struct Line {
    Point2 a{};
    Point2 b{};
    double half = 0.0; // Of its width
    std::size_t bar = 0;
    bool isWall = false;
};

double DistanceTo(const Line& line, const Point2& p) {
    const Point2 way{line.b.x - line.a.x, line.b.y - line.a.y};
    const double size = way.x * way.x + way.y * way.y;
    const double t = size > 0.0 ? std::clamp(((p.x - line.a.x) * way.x + (p.y - line.a.y) * way.y) / size, 0.0, 1.0) : 0.0;
    return std::max(0.0, std::hypot(p.x - line.a.x - way.x * t, p.y - line.a.y - way.y * t) - line.half);
}

bool IsInside(const std::vector<std::vector<Vec3>>& loops, const Point2& p) {
    bool inside = false;
    for (const auto& loop : loops) {
        for (std::size_t i = 0, j = loop.size() - 1; i < loop.size(); j = i++) {
            if ((loop[i].y > p.y) != (loop[j].y > p.y) && p.x < (loop[j].x - loop[i].x) * (p.y - loop[i].y) / (loop[j].y - loop[i].y) + loop[i].x) {
                inside = !inside;
            }
        }
    }
    return inside;
}

/// What the floor rests on: beams and walls whose top is at it, and columns that reach it
std::vector<Line> Below(const IfcDocument& building, const StructureModel& model, const Aabb3& floor) {
    const auto carries = [&](double top) { return top > floor.min.z - 0.1 && top < floor.max.z + 0.05; };
    const auto isUnder = [&](const Point2& a, const Point2& b) {
        return std::max(a.x, b.x) > floor.min.x - 0.5 && std::min(a.x, b.x) < floor.max.x + 0.5 && std::max(a.y, b.y) > floor.min.y - 0.5 && std::min(a.y, b.y) < floor.max.y + 0.5;
    };
    std::vector<Line> out;
    for (const auto& member : model.members) {
        if (member.isColumn) {
            if (carries(member.b.z) && !member.pieces.empty() && isUnder({member.b.x, member.b.y}, {member.b.x, member.b.y})) {
                out.push_back({{member.b.x, member.b.y}, {member.b.x, member.b.y}, 0.0, member.pieces.back().bar, false});
            }
            continue;
        }
        const double half = (std::abs(member.up.z) * member.height + std::abs(member.side.z) * member.width) * 0.5;
        for (const auto& piece : member.pieces) {
            const Vec3& a = model.nodes[model.bars[piece.bar].from].at;
            const Vec3& b = model.nodes[model.bars[piece.bar].to].at;
            if (carries((member.a.z + member.b.z) * 0.5 + half) && isUnder({a.x, a.y}, {b.x, b.y})) {
                out.push_back({{a.x, a.y}, {b.x, b.y}, 0.0, piece.bar, false});
            }
        }
    }
    for (const auto& wall : building.Elements()) {
        const auto form = wall.type == IfcElementType::Wall && carries(wall.bounds.max.z) ? FormOf(wall) : std::nullopt;
        if (const auto line = form && form->width > 0.08 ? PlanLineOf(*form) : std::nullopt) { // Thinner ones carry nothing.
            const Point2 end = line->At(line->length, 0.0);
            if (isUnder(line->start, end)) {
                out.push_back({line->start, end, form->width * 0.5, 0, true});
            }
        }
    }
    return out;
}

} // namespace

FloorLoads FloorLoadsOf(const IfcDocument& building, const StructureModel& model, double use) {
    FloorLoads out;
    out.weight.assign(model.bars.size(), 0.0);
    out.use.assign(model.bars.size(), 0.0);
    const PartAmounts amounts(building);
    for (const auto& floor : building.Elements()) {
        if (floor.type != IfcElementType::Slab && floor.type != IfcElementType::Roof) {
            continue;
        }
        const auto form = FormOf(floor);
        const auto lines = form && !form->outline.empty() ? Below(building, model, floor.bounds) : std::vector<Line>{};
        if (std::none_of(lines.begin(), lines.end(), [](const Line& line) { return !line.isWall; })) {
            continue; // On the ground, or on walls alone
        }
        // Each piece of the floor goes to what is nearest to it.
        const Aabb3& box = floor.bounds;
        const double most = 40'000.0;
        const double cell = std::max(0.1, std::sqrt(box.SizeX() * box.SizeY() / most));
        const auto countX = std::max(1, static_cast<int>(std::ceil(box.SizeX() / cell)));
        const auto countY = std::max(1, static_cast<int>(std::ceil(box.SizeY() / cell)));
        const Point2 step{box.SizeX() / countX, box.SizeY() / countY};
        std::vector<double> cells(lines.size(), 0.0);
        double all = 0.0;
        for (int i = 0; i < countX; ++i) {
            for (int j = 0; j < countY; ++j) {
                const Point2 p{box.min.x + (i + 0.5) * step.x, box.min.y + (j + 0.5) * step.y};
                if (!IsInside(form->outline, p)) {
                    continue;
                }
                double least = std::numeric_limits<double>::infinity();
                std::size_t nearest = 0;
                for (std::size_t k = 0; k < lines.size(); ++k) {
                    if (const double far = DistanceTo(lines[k], p); far < least - 1e-9) {
                        least = far;
                        nearest = k;
                    }
                }
                cells[nearest] += 1.0;
                all += 1.0;
            }
        }
        if (all <= 0.0) {
            continue;
        }
        const double area = all * step.x * step.y;
        const double weight = amounts.MassOf(floor) * kGravity;
        out.weightN += weight;
        out.useN += area * use;
        for (std::size_t k = 0; k < lines.size(); ++k) {
            const double share = cells[k] / all;
            if (lines[k].isWall) {
                out.onWallsN += share * (weight + area * use);
                continue;
            }
            const auto& bar = model.bars[lines[k].bar];
            const Vec3& a = model.nodes[bar.from].at;
            const Vec3& b = model.nodes[bar.to].at;
            const double length = std::hypot(b.x - a.x, b.y - a.y, b.z - a.z);
            out.weight[lines[k].bar] += share * weight / length;
            out.use[lines[k].bar] += share * area * use / length;
        }
    }
    return out;
}

} // namespace spark3d::bim
