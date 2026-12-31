#include "run_joints.hpp"

#include "spark3d/bim/element_shape.hpp"
#include "spark3d/bim/part_details.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <tuple>

namespace spark3d::bim {

namespace {

constexpr double kMeets = 0.005; // Meters
constexpr double kCell = 4.0;
constexpr long kMostCells = 4096; // For one run. Longer ones are looked at each time.

using Cell = std::tuple<long, long, long>;

Cell CellOf(const Vec3& p, double size) {
    return {std::lround(std::floor(p.x / size)), std::lround(std::floor(p.y / size)), std::lround(std::floor(p.z / size))};
}

double Between(const Vec3& a, const Vec3& b) {
    return std::hypot(a.x - b.x, a.y - b.y, a.z - b.z);
}

template <typename Visit>
void ForCells(const Vec3& low, const Vec3& high, double size, const Visit& visit) {
    const auto [x0, y0, z0] = CellOf(low, size);
    const auto [x1, y1, z1] = CellOf(high, size);
    for (long x = x0; x <= x1; ++x) {
        for (long y = y0; y <= y1; ++y) {
            for (long z = z0; z <= z1; ++z) {
                visit(Cell{x, y, z});
            }
        }
    }
}

/// Finds the runs whose line goes past a place.
class RunFinder {
public:
    explicit RunFinder(const std::vector<IfcElement>& parts) : parts_(parts) {
        for (std::size_t i = 0; i < parts.size(); ++i) {
            if (!IsServiceRun(parts[i])) {
                continue;
            }
            const auto& line = parts[i].form->line;
            const Vec3 low{std::min(line[0].x, line[1].x) - kMeets, std::min(line[0].y, line[1].y) - kMeets, std::min(line[0].z, line[1].z) - kMeets};
            const Vec3 high{std::max(line[0].x, line[1].x) + kMeets, std::max(line[0].y, line[1].y) + kMeets, std::max(line[0].z, line[1].z) + kMeets};
            const double cells = ((high.x - low.x) / kCell + 1.0) * ((high.y - low.y) / kCell + 1.0) * ((high.z - low.z) / kCell + 1.0);
            if (!(cells < kMostCells)) {
                long_.push_back(i);
                continue;
            }
            ForCells(low, high, kCell, [&](const Cell& cell) { cells_[cell].push_back(i); });
        }
    }

    /// The run of this type that the place lies on, away from its ends
    [[nodiscard]] std::optional<std::size_t> At(const Vec3& p, IfcElementType type, const std::vector<RunJoint::End>& ends) const {
        const auto isThere = [&](std::size_t i) {
            const auto& line = parts_[i].form->line;
            const bool isOwn = std::any_of(ends.begin(), ends.end(), [&](const auto& each) { return each.run == i; });
            if (isOwn || parts_[i].type != type) {
                return false;
            }
            const double length = Between(line[0], line[1]);
            const double along = ((p.x - line[0].x) * (line[1].x - line[0].x) + (p.y - line[0].y) * (line[1].y - line[0].y) + (p.z - line[0].z) * (line[1].z - line[0].z)) / length;
            const double at = along / length;
            const Vec3 foot{line[0].x + (line[1].x - line[0].x) * at, line[0].y + (line[1].y - line[0].y) * at, line[0].z + (line[1].z - line[0].z) * at};
            return along > kMeets && along < length - kMeets && Between(foot, p) < kMeets;
        };
        const auto cell = cells_.find(CellOf(p, kCell));
        for (const auto* some : {cell == cells_.end() ? nullptr : &cell->second, &long_}) {
            if (some) {
                const auto found = std::find_if(some->begin(), some->end(), isThere);
                if (found != some->end()) {
                    return *found;
                }
            }
        }
        return std::nullopt;
    }

private:
    const std::vector<IfcElement>& parts_;
    std::map<Cell, std::vector<std::size_t>> cells_;
    std::vector<std::size_t> long_;
};

} // namespace

bool IsServiceRun(const IfcElement& part) {
    return (part.type == IfcElementType::Duct || part.type == IfcElementType::Pipe) && part.form && part.form->line.size() == 2 && Between(part.form->line[0], part.form->line[1]) > kMeets &&
           !IsDetail(part);
}

std::vector<RunJoint> RunJointsOf(const std::vector<IfcElement>& parts) {
    std::vector<RunJoint> joints;
    std::map<Cell, std::vector<std::size_t>> places; // The joints in small cells
    constexpr double kSmall = 0.05;
    for (std::size_t i = 0; i < parts.size(); ++i) {
        if (!IsServiceRun(parts[i])) {
            continue;
        }
        for (const std::size_t end : {0U, 1U}) {
            const Vec3& at = parts[i].form->line[end];
            std::optional<std::size_t> found;
            ForCells({at.x - kMeets, at.y - kMeets, at.z - kMeets}, {at.x + kMeets, at.y + kMeets, at.z + kMeets}, kSmall, [&](const Cell& cell) {
                const auto there = places.find(cell);
                for (const std::size_t j : there == places.end() ? std::vector<std::size_t>{} : there->second) {
                    const auto& other = parts[joints[j].ends.front().run];
                    if (!found && other.type == parts[i].type && other.phase == parts[i].phase && Between(joints[j].at, at) < kMeets) {
                        found = j;
                    }
                }
            });
            if (found) {
                joints[*found].ends.push_back({i, end});
            } else {
                places[CellOf(at, kSmall)].push_back(joints.size());
                joints.push_back({at, {{i, end}}, std::nullopt});
            }
        }
    }
    const RunFinder finder(parts);
    for (auto& joint : joints) {
        joint.through = finder.At(joint.at, parts[joint.ends.front().run].type, joint.ends);
    }
    return joints;
}

RunAxes AxesOf(const PartForm& run) {
    const Vec3& a = run.line.front();
    const Vec3& b = run.line.back();
    RunAxes out;
    out.length = Between(a, b);
    out.along = {(b.x - a.x) / out.length, (b.y - a.y) / out.length, (b.z - a.z) / out.length};
    const double flat = std::hypot(out.along.x, out.along.y);
    out.side = flat > 1e-6 ? Vec3{-out.along.y / flat, out.along.x / flat, 0.0} : Vec3{0.0, 1.0, 0.0};
    out.up = {out.along.y * out.side.z - out.along.z * out.side.y, out.along.z * out.side.x - out.along.x * out.side.z, out.along.x * out.side.y - out.along.y * out.side.x};
    return out;
}

std::vector<Vec3> DrawnLine(const IfcElement& run) {
    const auto axes = AxesOf(*run.form);
    const Vec3& start = run.form->line.front();
    double from = axes.length;
    double to = 0.0;
    for (const auto& p : ShapeOf(run).points) {
        const double along = (p.x - start.x) * axes.along.x + (p.y - start.y) * axes.along.y + (p.z - start.z) * axes.along.z;
        from = std::min(from, along);
        to = std::max(to, along);
    }
    const auto at = [&](double along) { return Vec3{start.x + axes.along.x * along, start.y + axes.along.y * along, start.z + axes.along.z * along}; };
    return from < to ? std::vector{at(from), at(to)} : run.form->line;
}

bool IsRound(IfcElementType type, const PartForm& run) {
    return run.line.size() == 2 && std::abs(run.width - run.height) < 1e-6 && (type == IfcElementType::Pipe || (type == IfcElementType::Duct && run.isRound));
}

} // namespace spark3d::bim
