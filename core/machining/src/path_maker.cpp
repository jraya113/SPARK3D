#include "path_maker.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

namespace spark3d::machining {

namespace {

constexpr double kAbove = 1.0;      // From here on down, the tool moves slowly
constexpr double kSafe = 5.0;       // Above everything
const double kSlant = std::tan(3.0 * std::numbers::pi / 180.0);

double Flat(const kernel::Vec3& a, const kernel::Vec3& b) {
    return std::hypot(b.x - a.x, b.y - a.y);
}

/// The start of the way, up to this length
std::vector<kernel::Vec3> StartOf(std::span<const kernel::Vec3> points, double length) {
    std::vector<kernel::Vec3> out{points.front()};
    for (std::size_t i = 1; i < points.size() && length > 0.0; ++i) {
        const double step = Flat(points[i - 1], points[i]);
        const double part = step > length ? length / step : 1.0;
        const auto& a = points[i - 1];
        const auto& b = points[i];
        out.push_back({a.x + (b.x - a.x) * part, a.y + (b.y - a.y) * part, a.z + (b.z - a.z) * part});
        length -= step;
    }
    return out;
}

double LengthOf(std::span<const kernel::Vec3> points) {
    double sum = 0.0;
    for (std::size_t i = 1; i < points.size(); ++i) {
        sum += Flat(points[i - 1], points[i]);
    }
    return sum;
}

MillJob JobOf(const MillTask& task) {
    MillJob job;
    job.stock = task.stock;
    job.tools = task.tools;
    job.lowest = task.floor;
    return job;
}

} // namespace

PathMaker::PathMaker(const MillTask& task, const std::atomic<bool>* cancel) : simulation_(JobOf(task)), cancel_(cancel) {
    safe_ = std::ceil(std::max(Highest(), task.floor) + kSafe);
}

double PathMaker::Highest() const {
    const auto& block = simulation_.Block();
    double top = -std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < block.top.size(); ++i) {
        if (block.top[i] > block.bottom[i]) {
            top = std::max(top, static_cast<double>(block.top[i]));
        }
    }
    return top;
}

bool PathMaker::Touches(std::span<const kernel::Vec3> points) const {
    const double step = std::max(tool_.Radius(), 0.1);
    for (std::size_t i = 1; i < points.size(); ++i) {
        const auto& a = points[i - 1];
        const auto& b = points[i];
        const int count = static_cast<int>(std::ceil(Flat(a, b) / step));
        for (int j = 0; j <= count; ++j) {
            const double part = count == 0 ? 0.0 : static_cast<double>(j) / count;
            if (MaterialAt(a.x + (b.x - a.x) * part, a.y + (b.y - a.y) * part) > std::min(a.z, b.z) + 0.02) {
                return true;
            }
        }
    }
    return false;
}

void PathMaker::Begin(const Operation& operation, const Tool& tool) {
    Update();
    operation_ = operation;
    tool_ = tool;
    room_ = HolderRoom(simulation_.Block(), tool_);
    isTooShort_ = false;
    first_ = moves_.motions.size();
    isPlaced_ = false;
}

std::vector<Motion> PathMaker::End() {
    Lift();
    return {moves_.motions.begin() + static_cast<std::ptrdiff_t>(first_), moves_.motions.end()};
}

void PathMaker::Update() {
    simulation_.AdvanceTo(moves_, moves_.motions.size(), cancel_);
    if (isPlaced_) {
        room_ = HolderRoom(simulation_.Block(), tool_);
    }
}

double PathMaker::MaterialAt(double x, double y, double around) const {
    const auto& block = simulation_.Block();
    const auto& grid = block.grid;
    const double reach = tool_.Radius() + around;
    const auto place = [](double value, int count) {
        return static_cast<int>(std::clamp(value, 0.0, static_cast<double>(count)));
    };
    const int endRow = place(std::ceil((y + reach - grid.front) / grid.stepY), grid.rows);
    const int endColumn = place(std::ceil((x + reach - grid.left) / grid.stepX), grid.columns);
    double top = -std::numeric_limits<double>::infinity();
    for (int row = place(std::floor((y - reach - grid.front) / grid.stepY), grid.rows); row < endRow; ++row) {
        for (int column = place(std::floor((x - reach - grid.left) / grid.stepX), grid.columns); column < endColumn; ++column) {
            const auto at = grid.At(column, row);
            if (block.top[at] > block.bottom[at] && block.top[at] > top &&
                std::hypot(grid.X(column) - x, grid.Y(row) - y) <= reach) {
                top = block.top[at];
            }
        }
    }
    return top;
}

void PathMaker::Fast(const kernel::Vec3& to) {
    Motion motion;
    motion.rapid = true;
    motion.from = here_;
    motion.to = to;
    motion.on = true;
    motion.tool = tool_.number;
    motion.speed = operation_.spindle;
    moves_.motions.push_back(motion);
    here_ = to;
}

void PathMaker::Cut(const kernel::Vec3& to) {
    if (room_.IsFreeAt(std::min(here_.z, to.z))) {
        CutStraight(to);
        return;
    }
    const auto from = here_;
    const int count = std::max(static_cast<int>(std::ceil(2.0 * Flat(from, to) / room_.Step())), 1);
    Points way{from};
    for (int i = 1; i <= count; ++i) {
        const double part = static_cast<double>(i) / count;
        kernel::Vec3 p{from.x + (to.x - from.x) * part, from.y + (to.y - from.y) * part, from.z + (to.z - from.z) * part};
        const double tip = room_.TipAt(p.x, p.y);
        if (tip > p.z + 0.001) {
            p.z = tip;
            isTooShort_ = true;
        }
        way.push_back(p);
    }
    way = Simplified(way, 0.0005);
    for (std::size_t i = 1; i < way.size(); ++i) {
        CutStraight(way[i]);
    }
}

void PathMaker::CutStraight(const kernel::Vec3& to) {
    const double flat = Flat(here_, to);
    const double down = here_.z - to.z;
    if (flat < 1.0e-6 && std::abs(down) < 1.0e-6) {
        return;
    }
    Motion motion;
    motion.from = here_;
    motion.to = to;
    motion.on = true;
    motion.tool = tool_.number;
    motion.speed = operation_.spindle;
    // On a steep way down, the tool goes down no faster than it may plunge
    const double steepness = std::max(down, 0.0) / std::hypot(flat, down);
    motion.feed = steepness * operation_.feed > operation_.plunge ? operation_.plunge / steepness : operation_.feed;
    moves_.motions.push_back(motion);
    here_ = to;
    isUp_ = false;
}

void PathMaker::Lift() {
    if (isPlaced_ && !isUp_) {
        Fast({here_.x, here_.y, safe_});
        isUp_ = true;
    }
}

/// Forth and back along the start of the way, so that the tool does not have to drill
void PathMaker::SlantDown(std::span<const kernel::Vec3> points, double from) {
    const auto start = StartOf(points, 4.0 * tool_.diameter);
    const double length = LengthOf(start);
    const double depth = from - points.front().z;
    const int turns = static_cast<int>(std::ceil(depth / (2.0 * length * kSlant)));
    double gone = 0.0;
    const auto height = [&]() { return std::max(depth * (1.0 - gone / (2.0 * length * turns)), 0.0); };
    for (int turn = 0; turn < turns; ++turn) {
        for (std::size_t i = 1; i < start.size(); ++i) {
            gone += Flat(start[i - 1], start[i]);
            Cut({start[i].x, start[i].y, start[i].z + height()});
        }
        for (std::size_t i = start.size() - 1; i > 0; --i) {
            gone += Flat(start[i - 1], start[i]);
            Cut({start[i - 1].x, start[i - 1].y, start[i - 1].z + (i == 1 && turn + 1 == turns ? 0.0 : height())});
        }
    }
}

bool PathMaker::Follow(std::span<const kernel::Vec3> points) {
    if (points.empty()) {
        return true;
    }
    const auto& first = points.front();
    const double material = MaterialAt(first.x, first.y);
    const bool isBuried = material > first.z + 0.05;
    if (isBuried && LengthOf(points) < tool_.diameter * 0.5 && tool_.shape != ToolShape::Ball) {
        return false;
    }
    Lift();
    if (!isPlaced_) {
        here_ = {first.x, first.y, safe_}; // The program goes there before the operation begins
        isPlaced_ = true;
        isUp_ = true;
    }
    Fast({first.x, first.y, safe_});
    // A sliver between two places of the grid stays unseen, but it is no higher than what is close to it
    const auto& grid = simulation_.Block().grid;
    const double higher = MaterialAt(first.x, first.y, 0.5 + 2.0 * std::max(grid.stepX, grid.stepY));
    const double near = std::min(std::max({higher, first.z, room_.TipAt(first.x, first.y)}) + kAbove, safe_);
    Fast({first.x, first.y, near});
    isUp_ = false;
    if (isBuried && LengthOf(points) > 0.5) {
        const double from = std::min(material + 0.1, near);
        Cut({first.x, first.y, from});
        SlantDown(points, from);
    } else {
        Cut(first);
    }
    GoOn(points.subspan(1));
    return true;
}

void PathMaker::GoOn(std::span<const kernel::Vec3> points) {
    for (const auto& point : points) {
        Cut(point);
    }
}

} // namespace spark3d::machining
