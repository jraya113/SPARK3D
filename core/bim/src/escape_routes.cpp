#include "outline.hpp"
#include "spark3d/bim/site_parts.hpp"
#include "spark3d/bim/element_shape.hpp"
#include "spark3d/bim/engineering_checks.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <optional>
#include <queue>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::bim {

namespace {

constexpr double kNoWay = std::numeric_limits<double>::infinity();
constexpr double kCut = 1.0;       // The plan of a storey is cut this far above its floor, in meters
constexpr double kNearGround = 1.2; // A door this near to the ground leads outside, a door higher up only to a balcony

/// The plan of one storey as a grid of small squares: what is walled off, what is outdoors, and how far it is to the
/// nearest door to the outside
class Storey {
public:
    Storey(const IfcDocument& building, double floor, const Aabb3& bounds, double cell)
        : floor_(floor), cell_(cell), minX_(bounds.min.x - 1.0), minY_(bounds.min.y - 1.0),
          columns_(static_cast<int>(std::ceil((bounds.SizeX() + 2.0) / cell)) + 1),
          rows_(static_cast<int>(std::ceil((bounds.SizeY() + 2.0) / cell)) + 1),
          cells_(static_cast<std::size_t>(columns_) * static_cast<std::size_t>(rows_)) {
        const auto& elements = building.Elements();
        for (std::size_t i = 0; i < elements.size(); ++i) {
            AddPart(elements[i], static_cast<int>(i));
        }
        for (std::size_t i = 0; i < elements.size(); ++i) {
            if (elements[i].type == IfcElementType::Door && IsCut(elements[i])) {
                AddDoor(building, elements[i], static_cast<int>(i));
            }
        }
        FindOutdoors();
    }

    [[nodiscard]] double Floor() const { return floor_; }
    [[nodiscard]] bool IsCut(const IfcElement& element) const {
        return element.bounds.min.z < floor_ + kCut && element.bounds.max.z > floor_ + kCut;
    }

    /// The doors that have the outside on one side
    [[nodiscard]] std::vector<int> OuterDoors() const {
        std::vector<int> doors;
        for (std::size_t at = 0; at < cells_.size(); ++at) {
            const int door = cells_[at].door;
            if (door < 0 || (!doors.empty() && doors.back() == door) || std::find(doors.begin(), doors.end(), door) != doors.end()) {
                continue;
            }
            ForSides(static_cast<int>(at), [&](int next) {
                if (cells_[static_cast<std::size_t>(next)].outdoors && (doors.empty() || doors.back() != door)) {
                    doors.push_back(door);
                }
            });
        }
        return doors;
    }

    void StartAtDoor(int door) {
        for (std::size_t at = 0; at < cells_.size(); ++at) {
            if (cells_[at].door == door) {
                Offer(static_cast<int>(at), 0.0, door);
            }
        }
    }

    struct Way {
        double length = kNoWay;
        int door = -1;
    };

    [[nodiscard]] Way ShortestFrom(const Aabb3& place) const {
        Way way;
        ForBox(place, [&](int at) {
            const Way& here = cells_[static_cast<std::size_t>(at)].way;
            if (here.length < way.length) {
                way = here;
            }
        });
        return way;
    }
    /// From the point of the place that is farthest from a door. Corners that nobody can reach don't count.
    [[nodiscard]] Way LongestFrom(const Aabb3& place, const std::vector<Loop>& inside) const {
        Way way;
        ForInside(inside, place, [&](int at) {
            const Cell& cell = cells_[static_cast<std::size_t>(at)];
            if (!cell.blocked && cell.way.length < kNoWay && (way.door < 0 || cell.way.length > way.length)) {
                way = cell.way;
            }
        });
        return way;
    }

    void StartAtStair(const Aabb3& stair, const Way& way) {
        ForBox(stair, [&](int at) {
            if (!cells_[static_cast<std::size_t>(at)].blocked) {
                Offer(at, way.length, way.door);
            }
        });
    }

    /// Finds the shortest ways from where the search was started
    void Spread() {
        while (!open_.empty()) {
            const auto [length, at] = open_.top();
            open_.pop();
            const Way way = cells_[static_cast<std::size_t>(at)].way;
            if (length > way.length) {
                continue;
            }
            const int column = at % columns_;
            const int row = at / columns_;
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    if ((dx != 0 || dy != 0) && IsFree(column + dx, row + dy) && IsFree(column + dx, row) && IsFree(column, row + dy)) {
                        Offer((row + dy) * columns_ + column + dx, length + cell_ * (dx != 0 && dy != 0 ? 1.41421356 : 1.0), way.door);
                    }
                }
            }
        }
    }

private:
    struct Cell {
        Way way;
        int owner = -1; // The wall or column that blocks it
        int door = -1;
        bool blocked = false;
        bool room = false;
        bool outdoors = false;
    };

    [[nodiscard]] double X(int column) const { return minX_ + (column + 0.5) * cell_; }
    [[nodiscard]] double Y(int row) const { return minY_ + (row + 0.5) * cell_; }
    [[nodiscard]] int ColumnAt(double x) const { return std::clamp(static_cast<int>(std::floor((x - minX_) / cell_)), 0, columns_ - 1); }
    [[nodiscard]] int RowAt(double y) const { return std::clamp(static_cast<int>(std::floor((y - minY_) / cell_)), 0, rows_ - 1); }

    [[nodiscard]] bool IsFree(int column, int row) const {
        if (column < 0 || row < 0 || column >= columns_ || row >= rows_) {
            return false;
        }
        const Cell& cell = cells_[static_cast<std::size_t>(row * columns_ + column)];
        return !cell.blocked && !cell.outdoors;
    }

    template <typename Use>
    void ForSides(int at, Use use) const {
        const int column = at % columns_;
        const int row = at / columns_;
        if (column > 0) use(at - 1);
        if (column + 1 < columns_) use(at + 1);
        if (row > 0) use(at - columns_);
        if (row + 1 < rows_) use(at + columns_);
    }

    template <typename Use>
    void ForBox(const Aabb3& box, Use use) const {
        for (int row = RowAt(box.min.y); row <= RowAt(box.max.y); ++row) {
            for (int column = ColumnAt(box.min.x); column <= ColumnAt(box.max.x); ++column) {
                use(row * columns_ + column);
            }
        }
    }

    /// The cells with their middle inside the loops
    template <typename Use>
    void ForInside(const std::vector<Loop>& loops, const Aabb3& box, Use use) const {
        std::vector<double> crossings;
        for (int row = RowAt(box.min.y); row <= RowAt(box.max.y); ++row) {
            const double y = Y(row);
            crossings.clear();
            for (const auto& loop : loops) {
                for (std::size_t i = 0; i < loop.size(); ++i) {
                    const Point2& a = loop[i];
                    const Point2& b = loop[(i + 1) % loop.size()];
                    if ((a.y > y) != (b.y > y)) {
                        crossings.push_back(a.x + (b.x - a.x) * (y - a.y) / (b.y - a.y));
                    }
                }
            }
            std::sort(crossings.begin(), crossings.end());
            for (std::size_t i = 0; i + 1 < crossings.size(); i += 2) {
                for (int column = ColumnAt(crossings[i]); column <= ColumnAt(crossings[i + 1]); ++column) {
                    if (X(column) >= crossings[i] && X(column) <= crossings[i + 1]) {
                        use(row * columns_ + column);
                    }
                }
            }
        }
    }

    /// Also the cells that the lines go through, so that thin walls have no gaps
    template <typename Use>
    void ForTouched(const std::vector<Loop>& loops, const Aabb3& box, Use use) const {
        ForInside(loops, box, use);
        for (const auto& loop : loops) {
            for (std::size_t i = 0; i < loop.size(); ++i) {
                const Point2& a = loop[i];
                const Point2& b = loop[(i + 1) % loop.size()];
                const int steps = static_cast<int>(std::ceil(std::hypot(b.x - a.x, b.y - a.y) / (cell_ * 0.25))) + 1;
                for (int step = 0; step <= steps; ++step) {
                    const double t = static_cast<double>(step) / steps;
                    use(RowAt(a.y + (b.y - a.y) * t) * columns_ + ColumnAt(a.x + (b.x - a.x) * t));
                }
            }
        }
    }

    [[nodiscard]] std::vector<Loop> CutOf(const IfcElement& element) const { return SectionOf(ShapeOf(element), 2, floor_ + kCut); }

    void AddPart(const IfcElement& element, int index) {
        using enum IfcElementType;
        if (!IsCut(element)) {
            return;
        }
        if (element.type == Space) {
            ForInside(CutOf(element), element.bounds, [&](int at) { cells_[static_cast<std::size_t>(at)].room = true; });
        } else if (element.type == Wall || element.type == Column || element.type == Window) {
            ForTouched(CutOf(element), element.bounds, [&](int at) {
                Cell& cell = cells_[static_cast<std::size_t>(at)];
                cell.blocked = true;
                if (cell.owner < 0 || element.type == Wall) {
                    cell.owner = index;
                }
            });
        }
    }

    void AddDoor(const IfcDocument& building, const IfcElement& door, int index) {
        std::vector<int> opened;
        ForTouched(CutOf(door), door.bounds, [&](int at) {
            Cell& cell = cells_[static_cast<std::size_t>(at)];
            cell.blocked = false;
            cell.door = index;
            opened.push_back(at);
        });
        // The lines of the wall go through cells beside the door too.
        const auto& elements = building.Elements();
        for (const int at : opened) {
            ForSides(at, [&](int next) {
                Cell& cell = cells_[static_cast<std::size_t>(next)];
                const bool ofHost = cell.owner >= 0 && elements[static_cast<std::size_t>(cell.owner)].globalId == door.hostGlobalId;
                if (cell.blocked && (ofHost || door.hostGlobalId.empty())) {
                    cell.blocked = false;
                    cell.door = index;
                }
            });
        }
    }

    void FindOutdoors() {
        std::vector<int> open{0};
        cells_[0].outdoors = true;
        while (!open.empty()) {
            const int at = open.back();
            open.pop_back();
            ForSides(at, [&](int next) {
                Cell& cell = cells_[static_cast<std::size_t>(next)];
                if (!cell.outdoors && !cell.blocked && !cell.room && cell.door < 0) {
                    cell.outdoors = true;
                    open.push_back(next);
                }
            });
        }
    }

    void Offer(int at, double length, int door) {
        Way& way = cells_[static_cast<std::size_t>(at)].way;
        if (length < way.length - 1e-9) {
            way = {length, door};
            open_.push({length, at});
        }
    }

    double floor_;
    double cell_;
    double minX_;
    double minY_;
    int columns_;
    int rows_;
    std::vector<Cell> cells_;
    using Next = std::pair<double, int>;
    std::priority_queue<Next, std::vector<Next>, std::greater<>> open_;
};

std::vector<Storey> StoreysOf(const IfcDocument& building) {
    std::optional<Aabb3> bounds;
    std::vector<double> floors;
    for (const auto& level : building.Levels()) {
        floors.push_back(level.elevationMeters);
    }
    for (const auto& each : building.Elements()) {
        using enum IfcElementType;
        if (each.type == Space && floors.empty()) {
            floors.push_back(each.bounds.min.z);
        }
        if (each.type == Wall || each.type == Space || each.type == Door || each.type == Stair || each.type == Column || each.type == Window) {
            const Aabb3& box = each.bounds;
            bounds = bounds ? Aabb3{{std::min(bounds->min.x, box.min.x), std::min(bounds->min.y, box.min.y), 0.0},
                                    {std::max(bounds->max.x, box.max.x), std::max(bounds->max.y, box.max.y), 0.0}}
                            : box;
        }
    }
    std::vector<Storey> storeys;
    if (!bounds) {
        return storeys;
    }
    std::sort(floors.begin(), floors.end());
    floors.erase(std::unique(floors.begin(), floors.end(), [](double a, double b) { return b - a < 0.3; }), floors.end());
    // Squares of 10 cm, or larger ones for a very large building, so that all storeys together stay small in memory
    constexpr double kMostOfStorey = 1.0e6;
    constexpr double kMostOfAll = 1.0e7;
    constexpr double kMostInRow = 2.0e4;
    const double wide = bounds->SizeX() + 2.0;
    const double deep = bounds->SizeY() + 2.0;
    const double most = std::min(kMostOfStorey, kMostOfAll / static_cast<double>(std::max<std::size_t>(1, floors.size())));
    const double cell = std::max({0.1, std::sqrt(wide * deep / most), std::max(wide, deep) / kMostInRow});
    for (const double floor : floors) {
        storeys.emplace_back(building, floor, *bounds, cell);
    }
    return storeys;
}

/// Ways go down or up the stairs until nothing gets shorter
void SpreadOverStairs(const IfcDocument& building, std::vector<Storey>& storeys) {
    for (auto& storey : storeys) {
        storey.Spread();
    }
    bool shorter = true;
    for (std::size_t round = 0; shorter && round <= storeys.size(); ++round) {
        shorter = false;
        for (const auto& stair : building.Elements()) {
            if (stair.type != IfcElementType::Stair) {
                continue;
            }
            const double run = std::hypot(std::max(stair.bounds.SizeX(), stair.bounds.SizeY()), stair.bounds.SizeZ());
            for (std::size_t i = 0; i + 1 < storeys.size(); ++i) {
                Storey& low = storeys[i];
                Storey& high = storeys[i + 1];
                if (stair.bounds.min.z > low.Floor() + 0.5 || stair.bounds.max.z < high.Floor() - 0.5) {
                    continue;
                }
                for (const auto& [from, to] : {std::pair{&low, &high}, std::pair{&high, &low}}) {
                    auto way = from->ShortestFrom(stair.bounds);
                    way.length += run;
                    if (way.door >= 0 && way.length < to->ShortestFrom(stair.bounds).length - 1e-6) {
                        to->StartAtStair(stair.bounds, way);
                        to->Spread();
                        shorter = true;
                    }
                }
            }
        }
    }
}

void StartAtExits(const IfcDocument& building, std::vector<Storey>& storeys) {
    const auto& elements = building.Elements();
    bool any = false;
    for (const bool nearGround : {true, false}) {
        for (auto& storey : storeys) {
            for (const int door : storey.OuterDoors()) {
                if (!nearGround || std::abs(elements[static_cast<std::size_t>(door)].bounds.min.z) <= kNearGround) {
                    storey.StartAtDoor(door);
                    any = true;
                }
            }
            if (any && !nearGround) {
                return; // Of a building that is not near height 0, the lowest storey with a door to the outside
            }
        }
        if (any) {
            return;
        }
    }
}

} // namespace

std::vector<EgressCheckResult> BimEngineeringTools::CheckEgressDistances(const IfcDocument& doc, double maxAllowedM) {
    if (HasSiteParts(doc)) {
        return CheckEgressDistances(WithoutSite(doc), maxAllowedM);
    }
    std::vector<EgressCheckResult> out;
    const bool anyRoom = std::any_of(doc.Elements().begin(), doc.Elements().end(),
                                     [](const IfcElement& each) { return each.type == IfcElementType::Space; });
    if (!anyRoom) {
        return out;
    }
    auto storeys = StoreysOf(doc);
    StartAtExits(doc, storeys);
    SpreadOverStairs(doc, storeys);
    for (const auto& room : doc.Elements()) {
        if (room.type != IfcElementType::Space) {
            continue;
        }
        Storey::Way way;
        for (const auto& storey : storeys) {
            if (storey.IsCut(room)) {
                way = storey.LongestFrom(room.bounds, SectionOf(ShapeOf(room), 2, storey.Floor() + kCut));
                break;
            }
        }
        EgressCheckResult r;
        r.spaceGlobalId = room.globalId;
        r.spaceName = room.name;
        r.nearestDoorId = way.door < 0 ? "NONE" : doc.Elements()[static_cast<std::size_t>(way.door)].globalId;
        r.travelDistanceM = way.door < 0 ? 999.0 : way.length;
        r.maxAllowedM = maxAllowedM;
        r.pass = way.door >= 0 && way.length <= maxAllowedM;
        out.push_back(std::move(r));
    }
    return out;
}

} // namespace spark3d::bim
