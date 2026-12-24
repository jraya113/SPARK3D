// Finds the exact shapes that a designer probably meant behind those that a scan has.
#include "spark3d/scan/exact.hpp"

#include "shapes.hpp"
#include "vectors.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numbers>
#include <optional>
#include <tuple>
#include <utility>

namespace spark3d::scan {

namespace {

constexpr double kDegree = std::numbers::pi / 180.0;
constexpr double kMostTurn = 3.0 * kDegree; // Even for a small region
constexpr std::array<Vec3, 3> kModelAxes{Vec3{1.0, 0.0, 0.0}, Vec3{0.0, 1.0, 0.0}, Vec3{0.0, 0.0, 1.0}};

using Matrix = std::array<double, 9>;

Vec3 Along(const Matrix& m, const Vec3& v) {
    return {m[0] * v.x + m[1] * v.y + m[2] * v.z, m[3] * v.x + m[4] * v.y + m[5] * v.z, m[6] * v.x + m[7] * v.y + m[8] * v.z};
}

double Trace(const Matrix& m) {
    return m[0] + m[4] + m[8];
}

/// The angle between two lines, from 0 to a right angle.
double AngleBetween(const Vec3& a, const Vec3& b) {
    return std::atan2(Norm(Cross(a, b)), std::abs(Dot(a, b)));
}

Vec3 Turned(const Vec3& v, const Vec3& axis, double angle) {
    return Add(Add(Times(v, std::cos(angle)), Cross(axis, v), std::sin(angle)), axis, Dot(axis, v) * (1.0 - std::cos(angle)));
}

struct Item {
    ExactSurface* surface = nullptr;
    const std::vector<Sample>* samples = nullptr;
    Certainty known;
    double mostTurn = 0.0; // How far its direction may turn
    double area = 0.0;
    int direction = -1; // In the list of directions
    Held held;

    [[nodiscard]] FittedShape& Shape() const { return surface->shape; }
};

/// Several regions that point the same way, or the opposite way.
struct Direction {
    Vec3 axis;
    std::vector<Item*> items;
    double mostTurn = 0.0;
    double area = 0.0;
    int along = -1; // The axis of the frame that it follows
};

/// The coarsest round number that is near enough.
std::optional<double> RoundNear(double value, double reach, const std::vector<double>& steps) {
    for (const double step : steps) {
        const double round = std::round(value / step) * step;
        if (step > 0.0 && std::abs(round - value) <= reach) {
            return round;
        }
    }
    return std::nullopt;
}

/// The smallest range of angles, in degrees, that has all of `angles`. A gap of less than `closes` counts as
/// covered, because scanners miss parts of holes. Then the range is the whole turn.
std::pair<double, double> RangeAround(std::vector<double> angles, double closes) {
    if (angles.empty()) {
        return {0.0, 360.0};
    }
    std::sort(angles.begin(), angles.end());
    double widest = angles.front() + 360.0 - angles.back();
    std::size_t after = 0;
    for (std::size_t i = 1; i < angles.size(); ++i) {
        if (angles[i] - angles[i - 1] > widest) {
            widest = angles[i] - angles[i - 1];
            after = i;
        }
    }
    if (widest < closes) {
        return {0.0, 360.0};
    }
    double first = angles[after];
    first = first >= 360.0 - 1.0e-9 ? first - 360.0 : first;
    return {first, first + 360.0 - widest};
}

double DegreesOf(double y, double x) {
    const double angle = std::atan2(y, x) / kDegree;
    return angle < 0.0 ? angle + 360.0 : angle;
}

class Designer {
public:
    Designer(std::vector<Item> items, const ExactOptions& options, double reach) : items_(std::move(items)), options_(options), reach_(reach) {}

    void Run(const std::vector<GivenSize>& given) {
        if (options_.directions) {
            FindDirections();
            FindFrame();
            Straighten();
        }
        if (options_.axes) {
            FindAxes();
        }
        if (options_.places) {
            RoundPlaces();
        }
        for (auto& item : items_) {
            const auto mine = std::find_if(given.begin(), given.end(), [&](const auto& g) { return g.region == item.surface->region; });
            RoundSizes(item, mine == given.end() ? GivenSize{} : *mine);
        }
    }

    /// The direction of the frame that a flat region is laid out along, if the part has one.
    [[nodiscard]] const std::optional<std::array<Vec3, 3>>& Frame() const { return frame_; }

private:
    /// Takes a shape that keeps to `held`, and lets the rest follow the scan. Returns false when that moves
    /// the region too far.
    bool Take(Item& item, const FittedShape& wanted, const Held& held, bool always = false) const {
        const auto fitted = Refine(wanted, *item.samples, 40000, held);
        const FittedShape next = fitted.value_or(wanted);
        const double moved = MovedBy(item, next);
        if (!always && !(moved <= 1.5 * reach_)) {
            return false;
        }
        item.Shape() = next;
        item.held = held;
        return true;
    }

public:
    static double MovedBy(const Item& item, const FittedShape& shape) {
        double most = 0.0;
        for (const auto& s : *item.samples) {
            most = std::max(most, std::abs(shape.Distance(s.point) - item.surface->measured.Distance(s.point)));
        }
        return most;
    }

private:
    void FindDirections() {
        std::vector<Item*> order;
        for (auto& item : items_) {
            if (item.Shape().kind != RegionKind::Ball) {
                order.push_back(&item);
            }
        }
        // The best known ones first, so that the others gather around them.
        std::stable_sort(order.begin(), order.end(), [](const Item* a, const Item* b) { return Trace(a->known.tilt) > Trace(b->known.tilt); });
        for (Item* item : order) {
            int best = -1;
            double least = item->mostTurn;
            for (std::size_t d = 0; d < directions_.size(); ++d) {
                if (const double angle = AngleBetween(directions_[d].axis, item->Shape().axis); angle <= least) {
                    least = angle;
                    best = static_cast<int>(d);
                }
            }
            if (best < 0) {
                best = static_cast<int>(directions_.size());
                directions_.push_back({item->Shape().axis, {}, 0.0, 0.0, -1});
            }
            auto& direction = directions_[static_cast<std::size_t>(best)];
            item->direction = best;
            direction.items.push_back(item);
            direction.area += item->area;
            direction.mostTurn = direction.items.size() == 1 ? item->mostTurn : std::min(direction.mostTurn, item->mostTurn);
        }
        for (auto& direction : directions_) {
            std::array<Vec3, 3> only{direction.axis, {}, {}};
            direction.along = 0;
            Settle(only, {&direction});
            direction.axis = only[0];
            direction.along = -1;
        }
    }

    /// Turns a frame as a whole until its axes agree best with all the regions that follow them.
    static void Settle(std::array<Vec3, 3>& frame, const std::vector<const Direction*>& directions) {
        for (int round = 0; round < 5; ++round) {
            std::vector<double> sums(9, 0.0), pull(3, 0.0);
            for (const Direction* direction : directions) {
                const Vec3 axis = frame[static_cast<std::size_t>(direction->along)];
                for (const Item* item : direction->items) {
                    const Vec3 measured = item->surface->measured.axis;
                    const Vec3 to = Dot(measured, axis) < 0.0 ? Times(axis, -1.0) : axis;
                    const Vec3 off = Minus(measured, to);
                    // A small turn w moves the axis by w x to
                    std::array<Vec3, 3> moves;
                    for (std::size_t i = 0; i < 3; ++i) {
                        moves[i] = Cross(kModelAxes[i], to);
                    }
                    for (std::size_t i = 0; i < 3; ++i) {
                        const Vec3 weighted = Along(item->known.tilt, moves[i]);
                        for (std::size_t k = 0; k < 3; ++k) {
                            sums[i * 3 + k] += Dot(weighted, moves[k]);
                        }
                        pull[i] += Dot(weighted, off);
                    }
                }
            }
            const double most = std::max({sums[0], sums[4], sums[8]});
            if (!(most > 0.0)) {
                return;
            }
            for (std::size_t i = 0; i < 3; ++i) { // Turns that nothing speaks about stay small.
                sums[i * 4] += 1.0e-9 * most;
            }
            if (!Solve(sums, pull, 3)) {
                return;
            }
            const Vec3 turn{pull[0], pull[1], pull[2]};
            const double angle = Norm(turn);
            if (!(angle < 0.2)) {
                return;
            }
            for (auto& axis : frame) {
                axis = Unit(Turned(axis, Unit(turn), angle));
            }
            if (angle < 1.0e-13) {
                return;
            }
        }
    }

    /// The three square directions that most of the part follows.
    void FindFrame() {
        if (directions_.empty()) {
            return;
        }
        std::vector<Direction*> order;
        for (auto& direction : directions_) {
            order.push_back(&direction);
        }
        std::stable_sort(order.begin(), order.end(), [](const Direction* a, const Direction* b) { return a->area > b->area; });
        Direction* first = order.front();
        Direction* second = nullptr;
        const auto isSquare = [](const Vec3& axis, double reach, const Direction& other) {
            return std::abs(0.5 * std::numbers::pi - AngleBetween(axis, other.axis)) <= reach + other.mostTurn;
        };
        for (Direction* each : order) {
            if (each != first && isSquare(first->axis, first->mostTurn, *each)) {
                second = each;
                break;
            }
        }
        std::array<Vec3, 3> frame{first->axis, second ? second->axis : SquareTo(first->axis), {}};
        frame[1] = Unit(Add(frame[1], frame[0], -Dot(frame[1], frame[0])));
        frame[2] = Cross(frame[0], frame[1]);
        first->along = 0;
        std::vector<const Direction*> followers{first};
        if (second) {
            second->along = 1;
            followers.push_back(second);
            for (Direction* each : order) {
                if (each->along < 0 && AngleBetween(frame[2], each->axis) <= std::max(first->mostTurn, second->mostTurn) + each->mostTurn) {
                    each->along = 2;
                    followers.push_back(each);
                    break;
                }
            }
        }
        Settle(frame, followers);
        FollowModel(frame, followers, second != nullptr);
        for (auto& each : directions_) {
            if (each.along >= 0) {
                each.axis = frame[static_cast<std::size_t>(each.along)];
            }
        }
        if (second) {
            frame_ = frame;
        }
        for (Direction* each : order) {
            if (each->along < 0) {
                Lean(*each, frame, second != nullptr);
            }
        }
    }

    /// Turns the frame onto the axes of the model when it is nearly there already.
    static void FollowModel(std::array<Vec3, 3>& frame, const std::vector<const Direction*>& followers, bool isWhole) {
        const auto nearest = [](const Vec3& v) {
            Vec3 best = kModelAxes[0];
            for (const auto& axis : kModelAxes) {
                best = std::abs(Dot(v, axis)) > std::abs(Dot(v, best)) ? axis : best;
            }
            return Dot(v, best) < 0.0 ? Times(best, -1.0) : best;
        };
        const auto fits = [&](const std::array<Vec3, 3>& next) {
            return std::all_of(followers.begin(), followers.end(), [&](const Direction* d) {
                return std::all_of(d->items.begin(), d->items.end(), [&](const Item* item) {
                    return AngleBetween(next[static_cast<std::size_t>(d->along)], item->surface->measured.axis) <= item->mostTurn;
                });
            });
        };
        if (isWhole) {
            const std::array<Vec3, 3> all{nearest(frame[0]), nearest(frame[1]), nearest(frame[2])};
            if (std::abs(Dot(Cross(all[0], all[1]), all[2])) > 0.5 && fits(all)) {
                frame = all;
                return;
            }
        }
        for (std::size_t i = 0; i < (isWhole ? 3U : 1U); ++i) { // Or only one of them, as after placing the scan on a flat side
            const Vec3 to = nearest(frame[i]);
            const Vec3 across = Cross(frame[i], to);
            const double angle = std::atan2(Norm(across), Dot(frame[i], to));
            auto next = frame;
            for (auto& axis : next) {
                axis = angle > 1.0e-14 ? Unit(Turned(axis, Unit(across), angle)) : axis;
            }
            next[i] = to;
            if (fits(next)) {
                frame = next;
                return;
            }
        }
    }

    /// A direction across one axis of the frame, maybe at an angle of whole 5 degrees to the others
    static void Lean(Direction& each, const std::array<Vec3, 3>& frame, bool isWhole) {
        for (std::size_t i = 0; i < (isWhole ? 3U : 1U); ++i) {
            const double off = std::abs(0.5 * std::numbers::pi - AngleBetween(frame[i], each.axis));
            if (off > each.mostTurn) {
                continue;
            }
            each.axis = Unit(Add(each.axis, frame[i], -Dot(each.axis, frame[i])));
            if (isWhole) {
                const Vec3& x = frame[(i + 1) % 3];
                const Vec3& y = frame[(i + 2) % 3];
                const double angle = std::atan2(Dot(each.axis, y), Dot(each.axis, x));
                const double whole = std::round(angle / (5.0 * kDegree)) * 5.0 * kDegree;
                if (std::abs(whole - angle) <= each.mostTurn) {
                    each.axis = Unit(Add(Times(x, std::cos(whole)), y, std::sin(whole)));
                }
            }
            return;
        }
    }

    void Straighten() {
        for (auto& item : items_) {
            if (item.direction < 0) {
                continue;
            }
            const auto& direction = directions_[static_cast<std::size_t>(item.direction)];
            FittedShape wanted = item.Shape();
            wanted.axis = Dot(wanted.axis, direction.axis) < 0.0 ? Times(direction.axis, -1.0) : direction.axis;
            Held held;
            held.tilt = true;
            if (Take(item, wanted, held)) {
                item.surface->isTurned = direction.items.size() > 1 || direction.along >= 0;
            } else {
                item.direction = -1;
            }
        }
    }

    struct Axis {
        int direction = -1;
        Vec3 place;
        std::vector<Item*> items;
    };

    /// How far a point is from an axis, as a vector.
    [[nodiscard]] static Vec3 Off(const Vec3& point, const Vec3& place, const Vec3& way) {
        const Vec3 d = Minus(point, place);
        return Add(d, way, -Dot(d, way));
    }

    void FindAxes() {
        std::vector<Axis> axes;
        std::vector<Item*> order;
        for (auto& item : items_) {
            const auto kind = item.Shape().kind;
            if (item.direction >= 0 && (kind == RegionKind::Cylinder || kind == RegionKind::Cone || kind == RegionKind::Ring)) {
                item.known = CertaintyOf(item.Shape(), *item.samples, std::max(item.Shape().error, 1.0e-3 * reach_));
                order.push_back(&item);
            }
        }
        std::stable_sort(order.begin(), order.end(), [](const Item* a, const Item* b) { return Trace(a->known.across) > Trace(b->known.across); });
        const auto nearest = [&](const Vec3& place, int direction) {
            Axis* best = nullptr;
            double least = reach_;
            for (auto& axis : axes) {
                const double off = direction >= 0 && axis.direction != direction ? 2.0 * reach_ : Norm(Off(place, axis.place, WayOf(axis)));
                if (off <= least) {
                    least = off;
                    best = &axis;
                }
            }
            return best;
        };
        for (Item* item : order) {
            if (Axis* axis = nearest(item->Shape().origin, item->direction)) {
                axis->items.push_back(item);
            } else {
                axes.push_back({item->direction, item->Shape().origin, {item}});
            }
        }
        for (auto& item : items_) {
            if (item.Shape().kind == RegionKind::Ball) {
                if (Axis* axis = nearest(item.Shape().origin, -1)) {
                    item.Shape().axis = WayOf(*axis);
                    item.known = CertaintyOf(item.Shape(), *item.samples, std::max(item.Shape().error, 1.0e-3 * reach_));
                    axis->items.push_back(&item);
                }
            }
        }
        for (auto& axis : axes) {
            Settle(axis);
            for (Item* item : axis.items) {
                FittedShape wanted = item->Shape();
                wanted.origin = Minus(wanted.origin, Off(wanted.origin, axis.place, WayOf(axis)));
                Held held = item->held;
                held.across = true;
                if (axis.items.size() > 1 && Take(*item, wanted, held)) {
                    item->surface->isCentered = true;
                }
            }
        }
        axes_ = std::move(axes);
    }

    [[nodiscard]] const Vec3& WayOf(const Axis& axis) const { return directions_[static_cast<std::size_t>(axis.direction)].axis; }

    /// Puts an axis where all of its regions together want it.
    void Settle(Axis& axis) const {
        const Vec3 way = WayOf(axis);
        const Vec3 u = SquareTo(way), v = Cross(way, u);
        std::vector<double> sums(4, 0.0), pull(2, 0.0);
        for (const Item* item : axis.items) {
            const Vec3 off = Off(item->Shape().origin, axis.place, way);
            const Vec3 alongU = Along(item->known.across, u), alongV = Along(item->known.across, v);
            sums[0] += Dot(alongU, u);
            sums[1] += Dot(alongU, v);
            sums[2] += Dot(alongV, u);
            sums[3] += Dot(alongV, v);
            pull[0] += Dot(alongU, off);
            pull[1] += Dot(alongV, off);
        }
        const double most = std::max(sums[0], sums[3]);
        sums[0] += 1.0e-9 * most;
        sums[3] += 1.0e-9 * most;
        if (most > 0.0 && Solve(sums, pull, 2)) {
            axis.place = Add(Add(axis.place, u, pull[0]), v, pull[1]);
        }
    }

    [[nodiscard]] static bool IsModelAxis(const Vec3& way) {
        return std::any_of(kModelAxes.begin(), kModelAxes.end(), [&](const Vec3& axis) { return Norm(Cross(axis, way)) < 1.0e-12; });
    }

    /// Rounds the coordinates of a place, but not the one along `way`.
    [[nodiscard]] Vec3 RoundPlace(const Vec3& place, const std::optional<Vec3>& way) const {
        Vec3 out = place;
        for (const auto& axis : kModelAxes) {
            if (way && std::abs(Dot(axis, *way)) > 0.5) {
                continue;
            }
            const double at = Dot(place, axis);
            out = Add(out, axis, RoundNear(at, 0.7 * reach_, options_.steps).value_or(at) - at);
        }
        return out;
    }

    void RoundPlaces() {
        for (auto& item : items_) {
            const auto& shape = item.Shape();
            if (shape.kind != RegionKind::Plane || !IsModelAxis(shape.axis)) {
                continue;
            }
            const double at = Dot(shape.origin, shape.axis);
            FittedShape wanted = shape;
            wanted.origin = Add(shape.origin, shape.axis, RoundNear(at, reach_, options_.steps).value_or(at) - at);
            Held held = item.held;
            held.along = true;
            item.surface->isRounded = Take(item, wanted, held) || item.surface->isRounded;
        }
        const auto move = [this](Item& item, const Vec3& by) {
            FittedShape wanted = item.Shape();
            wanted.origin = Add(wanted.origin, by);
            Held held = item.held;
            held.across = true;
            item.surface->isRounded = Take(item, wanted, held) || item.surface->isRounded;
        };
        std::vector<const Item*> done;
        for (auto& axis : axes_) {
            const bool isAlong = IsModelAxis(WayOf(axis));
            for (Item* item : axis.items) {
                done.push_back(item);
                if (isAlong) {
                    const Vec3 to = RoundPlace(axis.place, WayOf(axis));
                    move(*item, Off(to, item->Shape().origin, WayOf(axis)));
                }
            }
        }
        for (auto& item : items_) {
            const auto& shape = item.Shape();
            if (shape.kind == RegionKind::Plane || std::find(done.begin(), done.end(), &item) != done.end()) {
                continue;
            }
            if (shape.kind == RegionKind::Ball) {
                FittedShape wanted = shape;
                wanted.origin = RoundPlace(shape.origin, std::nullopt);
                Held held = item.held;
                held.across = held.along = true;
                item.surface->isRounded = Take(item, wanted, held) || item.surface->isRounded;
            } else if (IsModelAxis(shape.axis)) {
                move(item, Minus(RoundPlace(shape.origin, shape.axis), shape.origin));
            }
        }
    }

    /// Whether the points are all around the axis, so that they say where it is, whatever the size.
    [[nodiscard]] static bool GoesAround(const Item& item) {
        const auto& shape = item.Shape();
        if (shape.kind != RegionKind::Cylinder && shape.kind != RegionKind::Ring) {
            return false;
        }
        const Vec3 x = SquareTo(shape.axis), y = Cross(shape.axis, x);
        std::vector<double> angles;
        for (const auto& s : *item.samples) {
            const Vec3 d = Minus(s.point, shape.origin);
            angles.push_back(DegreesOf(Dot(d, y), Dot(d, x)));
        }
        const auto [from, to] = RangeAround(std::move(angles), 100.0);
        return to - from >= 360.0;
    }

    void RoundSizes(Item& item, const GivenSize& given) const {
        const auto kind = item.Shape().kind;
        const bool goesAround = GoesAround(item);
        const auto set = [&](double FittedShape::*size, bool Held::*hold, const std::optional<double>& typed, const std::optional<double>& round) {
            if (!typed && !(options_.sizes && round && *round > 0.0)) {
                return;
            }
            FittedShape wanted = item.Shape();
            wanted.*size = typed.value_or(round.value_or(0.0));
            Held held = item.held;
            held.*hold = true;
            if (goesAround) { // It would only move to where the scan has fewer points.
                held.tilt = held.across = true;
            }
            if (Take(item, wanted, held, typed.has_value())) {
                item.surface->isRounded = true;
            }
        };
        const auto half = [&](double radius) { // Diameters are round, not radii.
            // The mean of many points is far better than one of them, so 16.4 mm in a rough scan is not 16.5 mm.
            const auto across = RoundNear(2.0 * radius, options_.reach > 0.0 ? reach_ : 0.5 * reach_, options_.steps);
            return across ? std::optional(0.5 * *across) : std::nullopt;
        };
        if (kind == RegionKind::Cylinder || kind == RegionKind::Ball || kind == RegionKind::Ring) {
            set(&FittedShape::radius, &Held::radius, given.radius, half(item.Shape().radius));
        }
        if (kind == RegionKind::Ring) {
            set(&FittedShape::tubeRadius, &Held::tubeRadius, given.tubeRadius, RoundNear(item.Shape().tubeRadius, 0.5 * reach_, options_.steps));
        }
        if (kind == RegionKind::Cone) {
            // A short piece of a cone says little about its angle, however far away the tip is.
            double nearest = std::numeric_limits<double>::max(), farthest = 0.0;
            for (const auto& s : *item.samples) {
                const double away = Norm(Minus(s.point, item.Shape().origin));
                nearest = std::min(nearest, away);
                farthest = std::max(farthest, away);
            }
            const double length = std::max(farthest - nearest, 1.0e-9);
            const auto whole = RoundNear(2.0 * item.Shape().halfAngle / kDegree, 2.0 * std::min(reach_ / length, kMostTurn) / kDegree, {15.0, 5.0, 1.0, 0.5});
            set(&FittedShape::halfAngle, &Held::angle, given.halfAngle, whole ? std::optional(0.5 * *whole * kDegree) : std::nullopt);
        }
    }

    std::vector<Item> items_;
    const ExactOptions& options_;
    double reach_;
    std::vector<Direction> directions_;
    std::vector<Axis> axes_;
    std::optional<std::array<Vec3, 3>> frame_;
};

/// Lays out the part of the shape that the points cover.
void Cover(ExactSurface& surface, const std::vector<Vec3>& points, const std::optional<std::array<Vec3, 3>>& frame) {
    auto& shape = surface.shape;
    const auto rangeOf = [&](const Vec3& way) {
        std::pair range{std::numeric_limits<double>::max(), std::numeric_limits<double>::lowest()};
        for (const auto& p : points) {
            const double at = Dot(Minus(p, shape.origin), way);
            range = {std::min(range.first, at), std::max(range.second, at)};
        }
        return range;
    };
    if (shape.kind == RegionKind::Plane) {
        // The narrowest rectangle, but along the directions of the part when that is hardly larger
        const Vec3 start = SquareTo(shape.axis);
        const auto areaOf = [&](const Vec3& way) {
            const auto a = rangeOf(way), b = rangeOf(Cross(shape.axis, way));
            return (a.second - a.first) * (b.second - b.first);
        };
        surface.xAxis = start;
        double least = areaOf(start);
        for (int i = 1; i < 90; ++i) {
            const Vec3 way = Turned(start, shape.axis, i * kDegree);
            if (const double area = areaOf(way); area < least) {
                least = area;
                surface.xAxis = way;
            }
        }
        const auto& ways = frame ? *frame : kModelAxes;
        for (const auto& way : ways) {
            if (std::abs(Dot(way, shape.axis)) < 1.0e-9 && areaOf(way) <= 1.3 * least) {
                surface.xAxis = way;
                break;
            }
        }
        // The origin goes to the middle, where it is easy to find.
        const Vec3 yAxis = Cross(shape.axis, surface.xAxis);
        const auto u = rangeOf(surface.xAxis), v = rangeOf(yAxis);
        shape.origin = Add(Add(shape.origin, surface.xAxis, 0.5 * (u.first + u.second)), yAxis, 0.5 * (v.first + v.second));
        surface.u1 = 0.5 * (u.second - u.first);
        surface.v1 = 0.5 * (v.second - v.first);
        surface.u0 = -surface.u1;
        surface.v0 = -surface.v1;
        return;
    }
    constexpr double kCloses = 100.0;
    if (shape.kind == RegionKind::Ball) {
        // A cap around the middle of the region, or all of it
        Vec3 middle;
        for (const auto& p : points) {
            middle = Add(middle, Unit(Minus(p, shape.origin)), 1.0 / static_cast<double>(points.size()));
        }
        const Vec3 way = Unit(middle);
        surface.u1 = 360.0;
        surface.v0 = -90.0;
        surface.v1 = 90.0;
        if (Norm(middle) > 0.3) {
            shape.axis = std::abs(Dot(way, shape.axis)) > 0.98 ? Times(shape.axis, Dot(way, shape.axis) < 0.0 ? -1.0 : 1.0) : way;
            double lowest = 90.0;
            for (const auto& p : points) {
                lowest = std::min(lowest, std::asin(std::clamp(Dot(Unit(Minus(p, shape.origin)), shape.axis), -1.0, 1.0)) / kDegree);
            }
            surface.v0 = lowest < -60.0 ? -90.0 : lowest;
        }
        surface.xAxis = SquareTo(shape.axis);
        return;
    }
    surface.xAxis = SquareTo(shape.axis);
    for (const auto& way : frame ? *frame : kModelAxes) {
        if (std::abs(Dot(way, shape.axis)) < 1.0e-9) {
            surface.xAxis = way;
            break;
        }
    }
    const Vec3 yAxis = Cross(shape.axis, surface.xAxis);
    std::vector<double> around, tube;
    for (const auto& p : points) {
        const Vec3 d = Minus(p, shape.origin);
        const double x = Dot(d, surface.xAxis), y = Dot(d, yAxis);
        around.push_back(DegreesOf(y, x));
        if (shape.kind == RegionKind::Ring) {
            tube.push_back(DegreesOf(Dot(d, shape.axis), std::hypot(x, y) - shape.radius));
        }
    }
    std::tie(surface.u0, surface.u1) = RangeAround(std::move(around), kCloses);
    if (shape.kind == RegionKind::Ring) {
        std::tie(surface.v0, surface.v1) = RangeAround(std::move(tube), kCloses);
        return;
    }
    std::tie(surface.v0, surface.v1) = rangeOf(shape.axis);
    if (shape.kind == RegionKind::Cylinder) {
        shape.origin = Add(shape.origin, shape.axis, surface.v0);
        surface.v1 -= surface.v0;
        surface.v0 = 0.0;
    } else {
        surface.v0 = std::max(0.0, surface.v0);
    }
}

} // namespace

double ScanMesh::UsualReach() const {
    return std::max(2.0 * scatter_, (isExact_ ? 2.0e-5 : 1.0e-4) * size_);
}

std::vector<ExactSurface> ScanMesh::Exact(const Regions& regions, const ExactOptions& options, const std::vector<GivenSize>& given) const {
    std::vector<char> wanted;
    for (const auto& region : regions.regions) {
        wanted.push_back(region.shape.kind != RegionKind::Free ? 1 : 0);
    }
    const auto samples = SamplesOf(regions.of, wanted);
    const double reach = options.reach > 0.0 ? options.reach : UsualReach();
    std::vector<ExactSurface> out;
    out.reserve(wanted.size()); // Items point into it.
    std::vector<Item> items;
    for (std::size_t r = 0; r < wanted.size(); ++r) {
        if (!wanted[r] || samples[r].size() < 3) {
            continue;
        }
        const auto& region = regions.regions[r];
        ExactSurface surface;
        surface.region = static_cast<int>(r);
        surface.hollow = region.hollow;
        surface.measured = surface.shape = region.shape;
        out.push_back(surface);
        Item item;
        item.surface = &out.back();
        item.samples = &samples[r];
        item.area = region.area;
        item.known = CertaintyOf(region.shape, samples[r], std::max(region.shape.error, 1.0e-6 * size_));
        Vec3 middle;
        for (const auto& s : samples[r]) {
            middle = Add(middle, s.point, 1.0 / static_cast<double>(samples[r].size()));
        }
        double farthest = 1.0e-9;
        for (const auto& s : samples[r]) {
            farthest = std::max(farthest, Norm(Minus(s.point, middle)));
        }
        const auto& k = item.known.tilt;
        const double least = SpreadOf({k[0], k[1], k[2], k[4], k[5], k[8]}).amounts[1]; // The smallest is around the direction itself.
        item.mostTurn = std::min(kMostTurn, reach / farthest + (least > 0.0 ? 3.0 / std::sqrt(least) : kMostTurn));
        items.push_back(std::move(item));
    }
    Designer designer(items, options, reach);
    designer.Run(given);
    std::vector<std::vector<Vec3>> points(wanted.size());
    for (std::size_t t = 0; t < corners_.size(); ++t) {
        if (const auto r = static_cast<std::size_t>(regions.of[t]); wanted[r]) {
            for (const auto i : corners_[t]) {
                points[r].push_back(points_[i]);
            }
        }
    }
    for (std::size_t i = 0; i < out.size(); ++i) {
        out[i].moved = Designer::MovedBy(items[i], out[i].shape);
        Cover(out[i], points[static_cast<std::size_t>(out[i].region)], designer.Frame());
    }
    return out;
}

std::vector<ExactSurface> ScanMesh::Exact(const Regions& regions, const ExactOptions& options) const {
    return Exact(regions, options, {});
}

} // namespace spark3d::scan
