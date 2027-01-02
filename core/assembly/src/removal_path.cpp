#include "spark3d/assembly/removal_path.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numbers>
#include <optional>
#include <random>
#include <string>
#include <utility>

namespace spark3d::assembly {

namespace {

using kernel::Plane3;
using kernel::Vec3;
using Surface = std::shared_ptr<const ContactSurface>;

constexpr double kPi = std::numbers::pi;

Vec3 operator+(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 operator-(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 operator*(const Vec3& v, double s) { return {v.x * s, v.y * s, v.z * s}; }
double Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 Cross(const Vec3& a, const Vec3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
double Length(const Vec3& v) { return std::sqrt(Dot(v, v)); }

/// A turn as a quaternion.
struct Turn {
    double w = 1.0;
    Vec3 v{};

    [[nodiscard]] Vec3 operator()(const Vec3& p) const {
        const Vec3 t = Cross(v, p) * 2.0;
        return p + t * w + Cross(v, t);
    }
};

Turn Scaled(const Turn& a, double s) { return {a.w * s, a.v * s}; }
Turn Sum(const Turn& a, const Turn& b) { return {a.w + b.w, a.v + b.v}; }
double Dot(const Turn& a, const Turn& b) { return a.w * b.w + Dot(a.v, b.v); }
Turn Unit(const Turn& a) { return Scaled(a, 1.0 / std::sqrt(Dot(a, a))); }

/// In radians
double AngleBetween(const Turn& a, const Turn& b) { return 2.0 * std::acos(std::min(1.0, std::abs(Dot(a, b)))); }

Turn Halfway(const Turn& a, Turn b, double share) {
    double same = Dot(a, b);
    if (same < 0.0) { // The other way around is shorter.
        b = Scaled(b, -1.0);
        same = -same;
    }
    if (same > 0.9999999) {
        return Unit(Sum(Scaled(a, 1.0 - share), Scaled(b, share)));
    }
    const double angle = std::acos(std::min(1.0, same));
    return Unit(Sum(Scaled(a, std::sin((1.0 - share) * angle)), Scaled(b, std::sin(share * angle))));
}

/// Where a part is: turned around its center, and then moved.
struct Pose {
    Vec3 shift{};
    Turn turn{};
};

Plane3 MotionOf(const Pose& pose, const Vec3& center) {
    return {center + pose.shift - pose.turn(center), pose.turn({0, 0, 1}), pose.turn({1, 0, 0})};
}

Pose PoseOf(const Plane3& motion, const Vec3& center) {
    const Vec3& x = motion.xDir;
    const Vec3& z = motion.normal;
    const Vec3 y = Cross(z, x);
    Turn turn;
    // The largest of the four comes first, so that nothing is divided by a small number.
    const std::array<double, 4> size{1 + x.x + y.y + z.z, 1 + x.x - y.y - z.z, 1 - x.x + y.y - z.z, 1 - x.x - y.y + z.z};
    switch (std::max_element(size.begin(), size.end()) - size.begin()) {
    case 0: turn = {size[0], {y.z - z.y, z.x - x.z, x.y - y.x}}; break;
    case 1: turn = {y.z - z.y, {size[1], x.y + y.x, z.x + x.z}}; break;
    case 2: turn = {z.x - x.z, {x.y + y.x, size[2], y.z + z.y}}; break;
    default: turn = {x.y - y.x, {z.x + x.z, y.z + z.y, size[3]}}; break;
    }
    turn = Unit(turn);
    return {motion.origin + turn(center) - center, turn};
}

Pose Halfway(const Pose& a, const Pose& b, double share) {
    return {a.shift + (b.shift - a.shift) * share, Halfway(a.turn, b.turn, share)};
}

struct Room {
    Vec3 min{1e300, 1e300, 1e300};
    Vec3 max{-1e300, -1e300, -1e300};

    void Add(const Vec3& p) {
        min = {std::min(min.x, p.x), std::min(min.y, p.y), std::min(min.z, p.z)};
        max = {std::max(max.x, p.x), std::max(max.y, p.y), std::max(max.z, p.z)};
    }
    void Add(const kernel::BoundingBox& box) {
        Add(box.min);
        Add(box.max);
    }
};

/// One corner of the ways that were found so far.
struct Node {
    Pose pose;
    int from = -1;
};

class Search {
public:
    Search(const std::vector<Surface>& moving, const std::vector<Surface>& obstacles) : moving_(moving) {
        Room own;
        for (const auto& part : moving) {
            own.Add(part->Bounds());
            step_ = std::min(step_, part->Thickness());
        }
        center_ = (own.min + own.max) * 0.5;
        reach_ = 0.5 * Length(own.max - own.min);
        double least = std::numeric_limits<double>::max();
        for (std::size_t i = 0; i < obstacles.size(); ++i) {
            if (Hits(obstacles[i], {})) {
                leftOut_.push_back(i);
                continue;
            }
            obstacles_.push_back(obstacles[i]);
            others_.Add(obstacles[i]->Bounds());
            // Nothing jumps through a part when no step is longer than the thicker one of the two.
            least = std::min(least, std::max(step_, obstacles[i]->Thickness()));
        }
        step_ = std::clamp(0.4 * least, 0.002 * reach_ + 1.0e-4, 0.1 * reach_ + 1.0e-4);
        for (const Vec3& axis : {Vec3{1, 0, 0}, Vec3{0, 1, 0}, Vec3{0, 0, 1}}) {
            AddDirection(axis);
        }
        for (const auto& parts : {std::cref(moving_), std::cref(obstacles_)}) {
            for (const auto& part : parts.get()) {
                for (const auto& direction : part->Directions()) {
                    if (directions_.size() >= 24) {
                        break;
                    }
                    AddDirection(direction);
                }
            }
        }
    }

    [[nodiscard]] const std::vector<std::size_t>& LeftOut() const { return leftOut_; }

    std::optional<std::vector<Pose>> Run(const RemovalOptions& options, const std::function<bool(double)>& goesOn) {
        nodes_ = {Node{}};
        if (obstacles_.empty()) {
            return std::vector<Pose>{{}, {{0, 0, 2.0 * reach_}, {}}};
        }
        if (auto straight = Leave(0, directions_)) {
            nodes_.push_back({*straight, 0});
            return Way(1);
        }
        const double size = Length(others_.max - others_.min);
        for (int i = 0; i < options.mostTries; ++i) {
            if (goesOn && !goesOn(static_cast<double>(i) / options.mostTries)) {
                wasStopped_ = true;
                return std::nullopt;
            }
            const auto before = nodes_.size();
            if (Chance() < 0.5) {
                Slide(size);
            } else {
                Reach(options.mayTurn);
            }
            for (auto n = before; n < nodes_.size(); ++n) {
                // Straight out: the way that it leads away from the others, and two more by chance
                const Vec3 away = center_ + nodes_[n].pose.shift - (others_.min + others_.max) * 0.5;
                std::vector<Vec3> ways{directions_[Pick(directions_.size())], directions_[Pick(directions_.size())]};
                if (const double length = Length(away); length > 1.0e-9) {
                    ways.push_back(away * (1.0 / length));
                }
                if (auto out = Leave(n, ways)) {
                    nodes_.push_back({*out, static_cast<int>(n)});
                    return Shorter(Way(nodes_.size() - 1));
                }
            }
        }
        return std::nullopt;
    }

    [[nodiscard]] bool WasStopped() const { return wasStopped_; }

    [[nodiscard]] RemovalPath Result(const std::vector<Pose>& way) const {
        RemovalPath out;
        out.center = center_;
        out.leftOut = leftOut_;
        double length = 0.0;
        for (std::size_t i = 0; i < way.size(); ++i) {
            length += i > 0 ? Distance(way[i - 1], way[i]) : 0.0;
            out.places.push_back(MotionOf(way[i], center_));
            out.lengths.push_back(length);
        }
        return out;
    }

private:
    void AddDirection(const Vec3& direction) {
        if (std::none_of(directions_.begin(), directions_.end(), [&](const Vec3& d) { return Dot(d, direction) > 0.9998; })) {
            directions_.push_back(direction);
        }
        const Vec3 back = direction * -1.0;
        if (std::none_of(directions_.begin(), directions_.end(), [&](const Vec3& d) { return Dot(d, back) > 0.9998; })) {
            directions_.push_back(back);
        }
    }

    /// Between 0 and 1. The same on every computer, unlike the distributions of the standard library.
    double Chance() { return static_cast<double>(random_() >> 11) * (1.0 / 9007199254740992.0); }
    std::size_t Pick(std::size_t count) { return std::min(count - 1, static_cast<std::size_t>(Chance() * static_cast<double>(count))); }

    /// How far the farthest point of the part goes, at most.
    [[nodiscard]] double Distance(const Pose& a, const Pose& b) const {
        return Length(b.shift - a.shift) + reach_ * AngleBetween(a.turn, b.turn);
    }

    [[nodiscard]] bool Hits(const Surface& obstacle, const Plane3& motion) const {
        return std::any_of(moving_.begin(), moving_.end(),
                           [&](const Surface& part) { return FindOverlap(*part, motion, *obstacle, {}).has_value(); });
    }

    [[nodiscard]] bool IsFree(const Pose& pose) const {
        const Plane3 motion = MotionOf(pose, center_);
        return std::none_of(obstacles_.begin(), obstacles_.end(), [&](const Surface& other) { return Hits(other, motion); });
    }

    [[nodiscard]] bool IsOutside(const Pose& pose) const {
        const Vec3 at = center_ + pose.shift;
        return at.x - reach_ > others_.max.x || at.x + reach_ < others_.min.x || at.y - reach_ > others_.max.y ||
               at.y + reach_ < others_.min.y || at.z - reach_ > others_.max.z || at.z + reach_ < others_.min.z;
    }

    /// The last free place on the way to `to`. The same as `from` when it cannot even start.
    [[nodiscard]] Pose Go(const Pose& from, const Pose& to) const {
        const int steps = std::max(1, static_cast<int>(std::ceil(Distance(from, to) / step_)));
        Pose last = from;
        for (int i = 1; i <= steps; ++i) {
            const Pose next = i == steps ? to : Halfway(from, to, static_cast<double>(i) / steps);
            if (!IsFree(next)) {
                break;
            }
            last = next;
        }
        return last;
    }

    [[nodiscard]] bool IsOpen(const Pose& from, const Pose& to) const { return Distance(Go(from, to), to) < 1.0e-9; }

    /// The nearest place outside of everything that a straight line leads to.
    std::optional<Pose> Leave(std::size_t node, const std::vector<Vec3>& ways) const {
        const Pose& from = nodes_[node].pose;
        std::optional<Pose> best;
        double least = std::numeric_limits<double>::max();
        for (const Vec3& way : ways) {
            const double far = ExitAlong(from, way);
            if (far >= least) {
                continue;
            }
            const Pose out{from.shift + way * far, from.turn};
            if (IsOpen(from, out)) {
                best = out;
                least = far;
            }
        }
        return best;
    }

    /// How far to go along a direction until the part is outside.
    [[nodiscard]] double ExitAlong(const Pose& from, const Vec3& way) const {
        const Vec3 at = center_ + from.shift;
        double far = std::numeric_limits<double>::max();
        const auto use = [&](double position, double direction, double low, double high) {
            if (std::abs(direction) > 1.0e-3) {
                const double end = direction > 0.0 ? high + reach_ : low - reach_;
                far = std::min(far, std::max(0.0, (end - position) / direction));
            }
        };
        use(at.x, way.x, others_.min.x, others_.max.x);
        use(at.y, way.y, others_.min.y, others_.max.y);
        use(at.z, way.z, others_.min.z, others_.max.z);
        return far * 1.0001 + 0.01;
    }

    /// Along an edge or an axis from a place that is known, which finds the way out of holes and slots.
    void Slide(double size) {
        // New places lead on more often than old ones.
        const auto from = Chance() < 0.5 ? nodes_.size() - 1 - Pick(std::min<std::size_t>(nodes_.size(), 10)) : Pick(nodes_.size());
        const Pose start = nodes_[from].pose;
        const double far = size * Chance() * Chance();
        const Pose end = Go(start, {start.shift + directions_[Pick(directions_.size())] * far, start.turn});
        Keep(end, from);
    }

    /// Toward a place by chance, from the nearest one that is known.
    void Reach(bool mayTurn) {
        Pose aim;
        const auto within = [&](double low, double high, double center) {
            return low - reach_ + Chance() * (high - low + 2.0 * reach_) - center;
        };
        aim.shift = {within(others_.min.x, others_.max.x, center_.x), within(others_.min.y, others_.max.y, center_.y),
                     within(others_.min.z, others_.max.z, center_.z)};
        std::size_t nearest = Pick(nodes_.size());
        const bool turns = mayTurn && Chance() < 0.6;
        if (turns) {
            const double a = Chance();
            const double b = 2.0 * kPi * Chance();
            const double c = 2.0 * kPi * Chance();
            aim.turn = {std::sqrt(1.0 - a) * std::sin(b), {std::sqrt(1.0 - a) * std::cos(b), std::sqrt(a) * std::sin(c), std::sqrt(a) * std::cos(c)}};
        }
        if (turns && Chance() < 0.4) { // Only turns, where it is
            aim.shift = nodes_[nearest].pose.shift;
        } else {
            double least = std::numeric_limits<double>::max();
            for (std::size_t i = 0; i < nodes_.size(); ++i) {
                const Pose& pose = nodes_[i].pose;
                const double distance = Length(aim.shift - pose.shift) + (turns ? 0.3 * reach_ * AngleBetween(aim.turn, pose.turn) : 0.0);
                if (distance < least) {
                    least = distance;
                    nearest = i;
                }
            }
        }
        const Pose start = nodes_[nearest].pose;
        if (!turns) {
            aim.turn = start.turn;
        }
        Keep(Go(start, aim), nearest);
    }

    void Keep(const Pose& pose, std::size_t from) {
        if (Distance(nodes_[from].pose, pose) > 0.5 * step_) {
            nodes_.push_back({pose, static_cast<int>(from)});
        }
    }

    [[nodiscard]] std::vector<Pose> Way(std::size_t end) const {
        std::vector<Pose> way;
        for (int n = static_cast<int>(end); n >= 0; n = nodes_[static_cast<std::size_t>(n)].from) {
            way.push_back(nodes_[static_cast<std::size_t>(n)].pose);
        }
        std::reverse(way.begin(), way.end());
        return way;
    }

    /// Leaves out corners that are not needed.
    std::vector<Pose> Shorter(std::vector<Pose> way) {
        for (std::size_t from = 0; from + 2 < way.size(); ++from) {
            for (std::size_t to = way.size() - 1; to > from + 1; --to) {
                if (IsOpen(way[from], way[to])) {
                    way.erase(way.begin() + static_cast<std::ptrdiff_t>(from) + 1, way.begin() + static_cast<std::ptrdiff_t>(to));
                    break;
                }
            }
        }
        for (int i = 0; i < 60 && way.size() > 2; ++i) { // Cuts corners
            const std::size_t at = 1 + Pick(way.size() - 2);
            const Pose before = Halfway(way[at - 1], way[at], Chance());
            const Pose after = Halfway(way[at], way[at + 1], Chance());
            if (Distance(way[at - 1], before) + Distance(before, after) + Distance(after, way[at + 1]) <
                    0.95 * (Distance(way[at - 1], way[at]) + Distance(way[at], way[at + 1])) &&
                IsOpen(before, after)) {
                way[at] = before;
                way.insert(way.begin() + static_cast<std::ptrdiff_t>(at) + 1, after);
            }
        }
        return way;
    }

    std::vector<Surface> moving_;
    std::vector<Surface> obstacles_;
    std::vector<std::size_t> leftOut_;
    std::vector<Vec3> directions_;
    std::vector<Node> nodes_;
    Room others_;
    Vec3 center_{};
    double reach_ = 0.0; // From the center to the farthest corner
    double step_ = std::numeric_limits<double>::max();
    bool wasStopped_ = false;
    std::mt19937_64 random_{20240501};
};

} // namespace

Plane3 RemovalPath::MotionAt(double at) const {
    if (places.empty()) {
        return {};
    }
    for (std::size_t i = 1; i < places.size(); ++i) {
        if (at <= lengths[i]) {
            const double way = lengths[i] - lengths[i - 1];
            const double share = way > 0.0 ? std::clamp((at - lengths[i - 1]) / way, 0.0, 1.0) : 1.0;
            return MotionOf(Halfway(PoseOf(places[i - 1], center), PoseOf(places[i], center), share), center);
        }
    }
    return places.back();
}

kernel::Result<RemovalPath> FindRemovalPath(const std::vector<Surface>& moving, const std::vector<Surface>& obstacles,
                                            const RemovalOptions& options, const std::function<bool(double)>& goesOn) {
    using Out = kernel::Result<RemovalPath>;
    const auto isMissing = [](const Surface& part) { return !part; };
    if (moving.empty() || std::any_of(moving.begin(), moving.end(), isMissing) || std::any_of(obstacles.begin(), obstacles.end(), isMissing)) {
        return Out::Failure("Select a part to take out");
    }
    Search search(moving, obstacles);
    const auto way = search.Run(options, goesOn);
    if (!way) {
        return Out::Failure(search.WasStopped() ? "The search was stopped"
                                                : "No way out was found. There may still be one that is very narrow");
    }
    return Out::Success(search.Result(*way));
}

} // namespace spark3d::assembly
