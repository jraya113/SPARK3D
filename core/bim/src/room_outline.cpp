#include "room_outline.hpp"

#include "outline.hpp"
#include "part_shape.hpp"
#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/element_shape.hpp"
#include "spark3d/bim/part_form.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <numeric>
#include <optional>
#include <unordered_map>
#include <utility>

namespace spark3d::bim {

namespace {

constexpr double kSame = 0.002;    // Points closer than this are one
constexpr double kCell = 2.0;      // Lines are looked up by squares of this size
constexpr const char* kFollows = "OutlineFrom";

double Cross(const Point2& a, const Point2& b) {
    return a.x * b.y - a.y * b.x;
}

Point2 Minus(const Point2& a, const Point2& b) {
    return {a.x - b.x, a.y - b.y};
}

bool IsIn(const Point2& p, const Loop& loop) {
    bool inside = false;
    for (std::size_t i = 0, j = loop.size() - 1; i < loop.size(); j = i++) {
        const Point2& a = loop[i];
        const Point2& b = loop[j];
        if ((a.y > p.y) != (b.y > p.y) && p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x) {
            inside = !inside;
        }
    }
    return inside;
}

/// The wall seen from above, or nothing when it does not reach this height
std::vector<Loop> PlanOf(const IfcElement& wall, double height) {
    const bool isWall = (wall.type == IfcElementType::Wall || wall.type == IfcElementType::CurtainWall) && wall.phase != BimPhase::Demolished;
    if (!isWall || wall.bounds.min.z > height || wall.bounds.max.z < height) {
        return {};
    }
    if (!wall.form || wall.form->footprint.empty()) {
        return SeenFrom(ShapeOf(wall), 2, true);
    }
    std::vector<Loop> out;
    for (const auto& loop : wall.form->footprint) {
        auto& flat = out.emplace_back();
        for (const auto& p : loop) {
            flat.push_back({p.x, p.y});
        }
    }
    return out;
}

using Cell = std::pair<std::int64_t, std::int64_t>;

struct CellHash {
    std::size_t operator()(const Cell& cell) const noexcept {
        return static_cast<std::size_t>(static_cast<std::uint64_t>(cell.first) * 0x9E3779B97F4A7C15ULL ^ static_cast<std::uint64_t>(cell.second) * 0xC2B2AE3D27D4EB4FULL);
    }
};
template <typename Value>
using Cells = std::unordered_map<Cell, std::vector<Value>, CellHash>;

Cell CellOf(const Point2& p, double size) {
    return {static_cast<std::int64_t>(std::floor(p.x / size)), static_cast<std::int64_t>(std::floor(p.y / size))};
}

} // namespace

struct WallNet::Impl {
    struct Line {
        Point2 from{};
        Point2 to{};
    };

    std::vector<Loop> walls; // All loops
    std::vector<Point2> points;
    std::vector<std::vector<int>> next; // From each point, counterclockwise
    std::vector<int> group;             // Points that hang together have the same one

    void AddPlan(std::vector<Loop> plan) {
        for (auto& loop : plan) {
            if (loop.size() >= 3) {
                walls.push_back(std::move(loop));
            }
        }
    }

    void Build() {
        std::vector<Line> lines;
        for (const auto& loop : walls) {
            for (std::size_t i = 0; i < loop.size(); ++i) {
                lines.push_back({loop[i], loop[(i + 1) % loop.size()]});
            }
        }
        Cells<std::size_t> cells;
        std::vector<std::size_t> seen(lines.size(), lines.size()); // The last line that this one was compared with
        std::vector<std::vector<double>> cuts(lines.size());
        for (std::size_t i = 0; i < lines.size(); ++i) {
            const auto low = CellOf({std::min(lines[i].from.x, lines[i].to.x) - kSame, std::min(lines[i].from.y, lines[i].to.y) - kSame}, kCell);
            const auto high = CellOf({std::max(lines[i].from.x, lines[i].to.x) + kSame, std::max(lines[i].from.y, lines[i].to.y) + kSame}, kCell);
            const bool isHuge = (high.first - low.first) * (high.second - low.second) > 1000000; // Lines a kilometer long at an angle are no wall.
            for (std::int64_t x = low.first; x <= high.first && !isHuge; ++x) {
                for (std::int64_t y = low.second; y <= high.second; ++y) {
                    if (!Touches(lines[i], x, y)) {
                        continue;
                    }
                    auto& cell = cells[{x, y}];
                    for (const std::size_t j : cell) {
                        if (std::exchange(seen[j], i) != i) {
                            Cut(lines[i], lines[j], cuts[i], cuts[j]);
                        }
                    }
                    cell.push_back(i);
                }
            }
        }
        Connect(lines, cuts);
    }

    /// True when the line comes near the middle of the cell
    static bool Touches(const Line& line, std::int64_t x, std::int64_t y) {
        const Point2 middle{(static_cast<double>(x) + 0.5) * kCell, (static_cast<double>(y) + 0.5) * kCell};
        const Point2 way = Minus(line.to, line.from);
        const double length = std::hypot(way.x, way.y);
        return length <= 0.0 || std::abs(Cross(way, Minus(middle, line.from))) / length <= kCell * 0.75 + kSame;
    }

    /// Adds the places where the lines cross, and where one ends at the other
    static void Cut(const Line& a, const Line& b, std::vector<double>& onA, std::vector<double>& onB) {
        const Point2 u = Minus(a.to, a.from);
        const Point2 v = Minus(b.to, b.from);
        const auto ends = [](const Line& line, const Point2& way, const Point2& p, std::vector<double>& on) {
            const double length = std::hypot(way.x, way.y);
            const Point2 to = Minus(p, line.from);
            const double along = length > 0.0 ? (to.x * way.x + to.y * way.y) / length : 0.0;
            if (length > 0.0 && std::abs(Cross(way, to)) / length <= kSame && along > kSame && along < length - kSame) {
                on.push_back(along / length);
            }
        };
        ends(a, u, b.from, onA);
        ends(a, u, b.to, onA);
        ends(b, v, a.from, onB);
        ends(b, v, a.to, onB);
        const double turn = Cross(u, v);
        if (std::abs(turn) < 1e-9) {
            return;
        }
        const double s = Cross(Minus(b.from, a.from), v) / turn;
        const double t = Cross(Minus(b.from, a.from), u) / turn;
        if (s > 0.0 && s < 1.0 && t > 0.0 && t < 1.0) {
            onA.push_back(s);
            onB.push_back(t);
        }
    }

    void Connect(const std::vector<Line>& lines, std::vector<std::vector<double>>& cuts) {
        Cells<int> places;
        const auto pointAt = [&](const Point2& p) {
            const Cell cell = CellOf(p, kSame);
            for (std::int64_t x = -1; x <= 1; ++x) {
                for (std::int64_t y = -1; y <= 1; ++y) {
                    if (const auto found = places.find({cell.first + x, cell.second + y}); found != places.end()) {
                        for (const int each : found->second) {
                            if (const Point2 by = Minus(points[static_cast<std::size_t>(each)], p); std::hypot(by.x, by.y) <= kSame) {
                                return each;
                            }
                        }
                    }
                }
            }
            points.push_back(p);
            places[cell].push_back(static_cast<int>(points.size()) - 1);
            return static_cast<int>(points.size()) - 1;
        };
        std::vector<std::pair<int, int>> sides;
        for (std::size_t i = 0; i < lines.size(); ++i) {
            auto& at = cuts[i];
            at.push_back(1.0);
            std::sort(at.begin(), at.end());
            int last = pointAt(lines[i].from);
            for (const double t : at) {
                const int now = pointAt({lines[i].from.x + (lines[i].to.x - lines[i].from.x) * t, lines[i].from.y + (lines[i].to.y - lines[i].from.y) * t});
                if (now != last) {
                    sides.emplace_back(std::min(last, now), std::max(last, now));
                }
                last = now;
            }
        }
        std::sort(sides.begin(), sides.end());
        sides.erase(std::unique(sides.begin(), sides.end()), sides.end());
        next.resize(points.size());
        group.resize(points.size());
        std::iota(group.begin(), group.end(), 0);
        for (const auto& [a, b] : sides) {
            next[static_cast<std::size_t>(a)].push_back(b);
            next[static_cast<std::size_t>(b)].push_back(a);
            group[static_cast<std::size_t>(GroupOf(a))] = GroupOf(b);
        }
        for (std::size_t i = 0; i < next.size(); ++i) {
            const auto angle = [&](int to) {
                const Point2 way = Minus(points[static_cast<std::size_t>(to)], points[i]);
                return std::atan2(way.y, way.x);
            };
            std::sort(next[i].begin(), next[i].end(), [&](int a, int b) { return angle(a) < angle(b); });
            group[i] = GroupOf(static_cast<int>(i));
        }
    }

    int GroupOf(int point) {
        auto at = static_cast<std::size_t>(point);
        while (group[at] != static_cast<int>(at)) {
            group[at] = group[static_cast<std::size_t>(group[at])];
            at = static_cast<std::size_t>(group[at]);
        }
        return static_cast<int>(at);
    }

    /// Around the space on the left of the line between two points
    [[nodiscard]] std::vector<int> Trace(int from, int to) const {
        std::vector<int> out;
        int a = from;
        int b = to;
        for (std::size_t i = 0; i <= 2 * points.size() * 4; ++i) {
            out.push_back(a);
            const auto& around = next[static_cast<std::size_t>(b)];
            const auto back = std::find(around.begin(), around.end(), a);
            const int then = back == around.begin() ? around.back() : *(back - 1); // The next one clockwise
            a = b;
            b = then;
            if (a == from && b == to) {
                return out;
            }
        }
        return {};
    }

    [[nodiscard]] Loop LoopOf(const std::vector<int>& around) const {
        Loop loop;
        for (const int each : around) {
            loop.push_back(points[static_cast<std::size_t>(each)]);
        }
        for (std::size_t i = 0; i < loop.size() && loop.size() > 3;) { // Without points in the middle of a side
            const Point2& a = loop[(i + loop.size() - 1) % loop.size()];
            const Point2& b = loop[i];
            const Point2 whole = Minus(loop[(i + 1) % loop.size()], a);
            const double length = std::hypot(whole.x, whole.y);
            if (length < 1e-9 || std::abs(Cross(whole, Minus(b, a))) / length < 1e-6) {
                loop.erase(loop.begin() + static_cast<std::ptrdiff_t>(i));
                i = i > 0 ? i - 1 : 0;
            } else {
                ++i;
            }
        }
        return loop;
    }

    /// The edge around the point, and the group of its lines
    [[nodiscard]] std::optional<std::pair<Loop, int>> EdgeAround(const Point2& at) const {
        std::map<double, std::pair<int, int>> crossed; // The lines to the right of the point, the nearest one first
        for (std::size_t a = 0; a < next.size(); ++a) {
            for (const int b : next[a]) {
                const Point2& p = points[a];
                const Point2& q = points[static_cast<std::size_t>(b)];
                if (p.y <= at.y && q.y > at.y) { // Upwards, so the point is on its left
                    const double x = p.x + (q.x - p.x) * (at.y - p.y) / (q.y - p.y);
                    if (x > at.x) {
                        crossed.emplace(x, std::pair{static_cast<int>(a), b});
                    }
                }
            }
        }
        for (const auto& [x, side] : crossed) {
            const auto around = Trace(side.first, side.second);
            Loop loop = LoopOf(around);
            if (loop.size() >= 3 && AreaOf(loop) > 1e-4 && IsIn(at, loop)) {
                return std::pair{std::move(loop), group[static_cast<std::size_t>(side.first)]};
            }
        }
        return std::nullopt;
    }

    /// Clockwise around the group whose lowest point this is
    [[nodiscard]] Loop EdgeFrom(int lowest) const {
        // Below the lowest point is free space. The last line counterclockwise has it on its left.
        return LoopOf(Trace(lowest, next[static_cast<std::size_t>(lowest)].back()));
    }

    [[nodiscard]] bool IsLower(std::size_t point, int than) const {
        const Point2& a = points[point];
        const Point2& b = points[static_cast<std::size_t>(than)];
        return a.y < b.y || (a.y == b.y && a.x < b.x);
    }

    /// The outer edges of everything that stands free in the space
    [[nodiscard]] std::vector<Loop> Islands(const Loop& edge, int own) const {
        std::map<int, int> lowest; // The lowest point of each group inside
        for (std::size_t i = 0; i < points.size(); ++i) {
            if (group[i] == own || next[i].empty() || !IsIn(points[i], edge)) {
                continue;
            }
            const auto [found, isNew] = lowest.emplace(group[i], static_cast<int>(i));
            if (!isNew && IsLower(i, found->second)) {
                found->second = static_cast<int>(i);
            }
        }
        std::vector<Loop> out;
        for (const auto& [name, start] : lowest) {
            Loop loop = EdgeFrom(start);
            if (loop.size() >= 3 && AreaOf(loop) < -1e-4) {
                out.push_back(std::move(loop));
            }
        }
        const auto all = out;
        std::erase_if(out, [&](const Loop& each) {
            return std::any_of(all.begin(), all.end(), [&](const Loop& other) { return AreaOf(other) < AreaOf(each) && IsIn(each.front(), other); });
        });
        return out;
    }
};

WallNet::WallNet(const std::vector<IfcElement>& elements, double height) : impl_(std::make_unique<Impl>()) {
    for (const auto& each : elements) {
        impl_->AddPlan(PlanOf(each, height));
    }
    impl_->Build();
}

WallNet::WallNet(const std::vector<IfcElement>& elements) : impl_(std::make_unique<Impl>()) {
    for (const auto& each : elements) {
        impl_->AddPlan(PlanOf(each, each.bounds.Center().z));
    }
    impl_->Build();
}

WallNet::~WallNet() = default;
WallNet::WallNet(WallNet&&) noexcept = default;
WallNet& WallNet::operator=(WallNet&&) noexcept = default;

Loop WallNet::OuterEdge() const {
    std::map<int, int> lowest; // The lowest point of each group
    for (std::size_t i = 0; i < impl_->points.size(); ++i) {
        if (impl_->next[i].empty()) {
            continue;
        }
        const auto [found, isNew] = lowest.emplace(impl_->group[i], static_cast<int>(i));
        if (!isNew && impl_->IsLower(i, found->second)) {
            found->second = static_cast<int>(i);
        }
    }
    Loop best;
    for (const auto& [name, start] : lowest) {
        Loop loop = impl_->EdgeFrom(start);
        if (loop.size() >= 3 && (best.empty() || AreaOf(loop) < AreaOf(best))) {
            best = std::move(loop);
        }
    }
    std::reverse(best.begin(), best.end());
    return best;
}

Result<Outline> WallNet::Around(const Point2& at, double z) const {
    using Answer = Result<Outline>;
    if (std::any_of(impl_->walls.begin(), impl_->walls.end(), [&](const Loop& loop) { return AreaOf(loop) > 0.0 && IsIn(at, loop); })) {
        return Answer::Failure("This place is inside a wall.");
    }
    const auto edge = impl_->EdgeAround(at);
    if (!edge) {
        return Answer::Failure("The walls around this place leave a gap.");
    }
    auto loops = impl_->Islands(edge->first, edge->second);
    loops.insert(loops.begin(), edge->first);
    Outline out;
    for (const auto& loop : loops) {
        auto& points = out.emplace_back();
        for (const auto& p : loop) {
            points.push_back({p.x, p.y, z});
        }
    }
    const std::string problem = ProblemOf(out);
    return problem.empty() ? Answer::Success(std::move(out)) : Answer::Failure(problem);
}

Point2 InnerPoint(const Outline& outline) {
    std::vector<Loop> loops;
    std::vector<Point2> points;
    for (const auto& loop : outline) {
        auto& flat = loops.emplace_back();
        for (const auto& p : loop) {
            flat.push_back({p.x, p.y});
            points.push_back({p.x, p.y});
        }
    }
    Point2 best{};
    double most = 0.0;
    for (const auto& t : TrianglesOf(loops)) {
        const Point2& a = points[t[0]];
        const Point2& b = points[t[1]];
        const Point2& c = points[t[2]];
        if (const double size = Cross(Minus(b, a), Minus(c, a)); size > most) {
            most = size;
            best = {(a.x + b.x + c.x) / 3.0, (a.y + b.y + c.y) / 3.0};
        }
    }
    return best;
}

namespace {

/// Calls `use` with the new outline of each room that follows its walls
template <typename Use>
void ForRooms(const std::vector<IfcElement>& elements, const Use& use) {
    std::map<std::int64_t, WallNet> nets; // By height in millimeters
    for (std::size_t i = 0; i < elements.size(); ++i) {
        const auto& room = elements[i];
        if (!FollowsWalls(room)) {
            continue;
        }
        const double z = BottomOf(room.type, *room.form);
        const auto key = static_cast<std::int64_t>(std::llround(z * 1000.0));
        auto net = nets.find(key);
        if (net == nets.end()) {
            net = nets.emplace(key, WallNet(elements, z + kRoomCut)).first;
        }
        use(i, net->second.Around(InnerPoint(room.form->outline), z));
    }
}

} // namespace

void UpdateRooms(std::vector<IfcElement>& elements) {
    std::vector<std::pair<std::size_t, Outline>> found;
    ForRooms(elements, [&](std::size_t room, Result<Outline> outline) {
        if (outline) {
            found.emplace_back(room, std::move(outline.value));
        }
    });
    for (auto& [room, outline] : found) {
        PartForm form = *elements[room].form;
        form.outline = std::move(outline);
        SetForm(elements[room], std::move(form));
    }
}

void SetFollowsWalls(IfcElement& room, bool follows) {
    if (follows) {
        room.properties[kFollows] = "Walls";
    } else {
        room.properties.erase(kFollows);
    }
}

bool FollowsWalls(const IfcElement& room) {
    return room.type == IfcElementType::Space && room.form && !room.form->outline.empty() && room.properties.contains(kFollows);
}

std::vector<std::string> OpenRooms(const IfcDocument& building) {
    std::vector<std::string> out;
    ForRooms(building.Elements(), [&](std::size_t room, const Result<Outline>& outline) {
        if (!outline) {
            out.push_back(building.Elements()[room].globalId);
        }
    });
    return out;
}

Result<Outline> RoomAround(const IfcDocument& building, std::string_view levelId, const Vec3& point) {
    const auto level = building.FindLevel(levelId);
    if (!level) {
        return Result<Outline>::Failure("Level not found: " + std::string(levelId));
    }
    return WallNet(building.Elements(), level->elevationMeters + kRoomCut).Around({point.x, point.y}, level->elevationMeters);
}

Result<std::string> AddRoomAround(IfcDocument& building, const std::string& id, const std::string& name, const std::string& levelId, const Vec3& point, double height) {
    using Answer = Result<std::string>;
    auto outline = RoomAround(building, levelId, point);
    if (!outline) {
        return Answer::Failure(outline.error);
    }
    if (height <= 0.01) {
        return Answer::Failure("The height has to be more than 10 mm.");
    }
    IfcElement room;
    room.globalId = id;
    room.name = name;
    room.type = IfcElementType::Space;
    room.levelGlobalId = levelId;
    room.materialName = "Interior Air";
    room.properties["Occupancy"] = "10";
    SetFollowsWalls(room, true);
    SetForm(room, AreaForm(std::move(outline.value), height));
    building.AddElement(room);
    return Answer::Success(id);
}

} // namespace spark3d::bim
