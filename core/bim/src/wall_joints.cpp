#include "wall_joints.hpp"

#include "part_shape.hpp"
#include "spark3d/bim/spatial_index.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <numbers>
#include <optional>
#include <utility>

namespace spark3d::bim {

namespace {

constexpr double kMeet = 0.005;     // Ends closer than this are at the same place
constexpr double kSameHeight = 0.01;
constexpr double kLongestTip = 4.0; // In halves of the thickness. Beyond that the corner of two walls is cut off.

struct Wall {
    std::size_t element = 0;
    PlanLine line{};
    double half = 0.0;
    double bottom = 0.0;
    double top = 0.0;
};

/// The end of a wall as seen from there: the way leads into the wall.
struct End {
    std::size_t wall = 0;
    bool isStart = true;
    Point2 at{};
    Point2 way{};
    double half = 0.0;

    [[nodiscard]] Point2 Left() const { return {at.x - way.y * half, at.y + way.x * half}; }
    [[nodiscard]] Point2 Right() const { return {at.x + way.y * half, at.y - way.x * half}; }
    [[nodiscard]] double Angle() const { return std::atan2(way.y, way.x); }
};

double Cross(const Point2& a, const Point2& b) {
    return a.x * b.y - a.y * b.x;
}

/// What closes a wall at one end, from its left side to its right one, both as seen from that end
using Cap = std::vector<Point2>;

class Joiner {
public:
    explicit Joiner(const std::vector<IfcElement>& elements) : elements_(elements) {
        for (std::size_t i = 0; i < elements.size(); ++i) {
            const auto& each = elements[i];
            if (each.type != IfcElementType::Wall || !each.form || each.phase == BimPhase::Demolished || !IsLevel(*each.form)) {
                continue;
            }
            const auto line = PlanLineOf(*each.form);
            const double bottom = BottomOf(each.type, *each.form);
            walls_.push_back({i, *line, each.form->width * 0.5, bottom, bottom + each.form->height});
        }
        caps_.resize(walls_.size());
        index_.Build(Lines());
    }

    std::vector<std::vector<Vec3>> Run() {
        for (const auto& [place, ends] : Nodes()) {
            JoinEnds(ends);
        }
        for (std::size_t i = 0; i < walls_.size(); ++i) {
            for (const bool isStart : {true, false}) {
                if (!caps_[i][isStart ? 0 : 1]) {
                    EndAtSide(EndOf(i, isStart));
                }
            }
        }
        std::vector<std::vector<Vec3>> out(elements_.size());
        for (std::size_t i = 0; i < walls_.size(); ++i) {
            out[walls_[i].element] = Footprint(i);
        }
        return out;
    }

private:
    /// The walls as boxes around their lines, to find those near a place
    [[nodiscard]] std::vector<IfcElement> Lines() const {
        std::vector<IfcElement> out;
        for (const auto& wall : walls_) {
            const Point2 a = wall.line.start;
            const Point2 b = wall.line.At(wall.line.length, 0.0);
            const double r = wall.half + kMeet;
            IfcElement box;
            box.bounds = {{std::min(a.x, b.x) - r, std::min(a.y, b.y) - r, wall.bottom}, {std::max(a.x, b.x) + r, std::max(a.y, b.y) + r, wall.top}};
            out.push_back(std::move(box));
        }
        return out;
    }

    [[nodiscard]] End EndOf(std::size_t wall, bool isStart) const {
        const auto& line = walls_[wall].line;
        return {wall, isStart, line.At(isStart ? 0.0 : line.length, 0.0), isStart ? line.way : Point2{-line.way.x, -line.way.y}, walls_[wall].half};
    }

    void Close(const End& end, Cap cap) { caps_[end.wall][end.isStart ? 0 : 1] = std::move(cap); }

    [[nodiscard]] bool SameHeight(std::size_t a, std::size_t b) const {
        return std::abs(walls_[a].bottom - walls_[b].bottom) < kSameHeight && std::abs(walls_[a].top - walls_[b].top) < kSameHeight;
    }

    [[nodiscard]] bool SameStory(std::size_t a, std::size_t b) const {
        return std::min(walls_[a].top, walls_[b].top) - std::max(walls_[a].bottom, walls_[b].bottom) > 0.1;
    }

    using Cell = std::array<std::int64_t, 2>;

    /// The ends that are at the same place, for walls of the same height, by the first end there
    std::map<std::size_t, std::vector<End>> Nodes() const {
        std::vector<End> ends;
        std::map<Cell, std::vector<std::size_t>> cells;
        std::map<std::size_t, std::vector<End>> nodes;
        std::vector<std::size_t> nodeOf;
        for (std::size_t wall = 0; wall < walls_.size(); ++wall) {
            for (const bool isStart : {true, false}) {
                const End end = EndOf(wall, isStart);
                const Cell cell{static_cast<std::int64_t>(std::floor(end.at.x / kMeet)), static_cast<std::int64_t>(std::floor(end.at.y / kMeet))};
                const std::size_t number = ends.size();
                std::size_t node = number;
                for (std::int64_t dx = -1; dx <= 1; ++dx) {
                    for (std::int64_t dy = -1; dy <= 1; ++dy) {
                        const auto found = cells.find({cell[0] + dx, cell[1] + dy});
                        for (const std::size_t other : found == cells.end() ? std::vector<std::size_t>{} : found->second) {
                            const bool isNear = std::hypot(ends[other].at.x - end.at.x, ends[other].at.y - end.at.y) <= kMeet;
                            if (node == number && isNear && ends[other].wall != wall && SameHeight(ends[other].wall, wall)) {
                                node = nodeOf[other];
                            }
                        }
                    }
                }
                ends.push_back(end);
                nodeOf.push_back(node);
                cells[cell].push_back(number);
                nodes[node].push_back(end);
            }
        }
        return nodes;
    }

    /// Where the left side of one wall meets the right side of the next one, going counterclockwise. Two points when
    /// they don't meet, or too far away.
    static std::array<Point2, 2> Corner(const End& a, const End& b) {
        const Point2 left = a.Left();
        const Point2 right = b.Right();
        const std::array<Point2, 2> apart{left, right};
        const double turn = Cross(a.way, b.way);
        if (std::abs(turn) < 0.02) {
            return apart;
        }
        const double t = Cross({right.x - left.x, right.y - left.y}, b.way) / turn;
        const Point2 at{left.x + a.way.x * t, left.y + a.way.y * t};
        const double s = (at.x - right.x) * b.way.x + (at.y - right.y) * b.way.y;
        if (std::min(t, s) < -kLongestTip * std::max(a.half, b.half)) {
            return apart;
        }
        return {at, at};
    }

    void JoinEnds(std::vector<End> ends) {
        if (ends.size() < 2) {
            return;
        }
        const Point2 middle = ends.front().at;
        for (auto& end : ends) {
            end.at = middle;
        }
        std::sort(ends.begin(), ends.end(), [](const End& a, const End& b) { return a.Angle() < b.Angle(); });
        std::vector<Cap> caps;
        for (std::size_t i = 0; i < ends.size(); ++i) {
            const End& end = ends[i];
            const auto left = Corner(end, ends[(i + 1) % ends.size()]);
            const auto right = Corner(ends[(i + ends.size() - 1) % ends.size()], end);
            const auto reach = [&](const Point2& p) { return (p.x - middle.x) * end.way.x + (p.y - middle.y) * end.way.y; };
            const double length = walls_[end.wall].line.length;
            if (reach(left[0]) > length * 0.5 || reach(right[1]) > length * 0.5) {
                return; // Too short for this joint
            }
            Cap cap{left[0]};
            // Where a sharp corner is cut off, this wall takes the piece between the two.
            if (std::hypot(left[1].x - left[0].x, left[1].y - left[0].y) > 1e-9 && Cross(end.way, ends[(i + 1) % ends.size()].way) < -0.02) {
                cap.push_back(left[1]);
            }
            cap.push_back(middle);
            cap.push_back(right[1]);
            caps.push_back(std::move(cap));
        }
        for (std::size_t i = 0; i < ends.size(); ++i) {
            Close(ends[i], std::move(caps[i]));
        }
    }

    /// Ends the wall at the face of the wall that its end lies in, or goes on to the far face of a lower one at a corner.
    void EndAtSide(const End& end) {
        const Wall& own = walls_[end.wall];
        const Aabb3 spot{{end.at.x - kMeet, end.at.y - kMeet, own.bottom}, {end.at.x + kMeet, end.at.y + kMeet, own.top}};
        for (const std::size_t each : index_.QueryAabb(spot)) {
            const Wall& other = walls_[each];
            if (each == end.wall || !SameStory(each, end.wall) || std::abs(Cross(end.way, other.line.way)) < 0.1) {
                continue;
            }
            const double along = other.line.Along(end.at);
            const bool atItsEnd = along < own.half + kMeet || along > other.line.length - own.half - kMeet;
            if (std::abs(other.line.Beside(end.at)) > other.half + kMeet || along < -kMeet || along > other.line.length + kMeet) {
                continue;
            }
            const double height = own.top - own.bottom;
            const bool goesOn = atItsEnd && height > other.top - other.bottom + kSameHeight;
            const Point2 inside{end.at.x + end.way.x, end.at.y + end.way.y};
            const double from = other.line.Beside(inside) > other.line.Beside(end.at) ? 1.0 : -1.0;
            const double face = (goesOn ? -from : from) * other.half;
            const auto toFace = [&](const Point2& p) {
                const double slope = Cross(other.line.way, end.way); // Beside the other wall for each meter along this one
                const double t = (face - other.line.Beside(p)) / slope;
                return Point2{p.x + end.way.x * t, p.y + end.way.y * t};
            };
            Close(end, {toFace(end.Left()), toFace(end.Right())});
            return;
        }
    }

    [[nodiscard]] std::vector<Vec3> Footprint(std::size_t wall) const {
        std::vector<Vec3> out;
        const auto add = [&](const Point2& p) {
            if (out.empty() || std::hypot(out.back().x - p.x, out.back().y - p.y) > 1e-6) {
                out.push_back({p.x, p.y, 0.0});
            }
        };
        for (const bool isStart : {true, false}) {
            const End end = EndOf(wall, isStart);
            const auto& cap = caps_[wall][isStart ? 0 : 1];
            for (const auto& p : cap ? *cap : Cap{end.Left(), end.Right()}) {
                add(p);
            }
        }
        return Straightened(std::move(out));
    }

    /// Without points in the middle of a straight side
    static std::vector<Vec3> Straightened(std::vector<Vec3> loop) {
        for (std::size_t i = 0; i < loop.size() && loop.size() > 3;) {
            const Vec3& a = loop[(i + loop.size() - 1) % loop.size()];
            const Vec3& b = loop[i];
            const Vec3& c = loop[(i + 1) % loop.size()];
            if (std::abs(Cross({b.x - a.x, b.y - a.y}, {c.x - b.x, c.y - b.y})) < 1e-9) {
                loop.erase(loop.begin() + static_cast<std::ptrdiff_t>(i));
            } else {
                ++i;
            }
        }
        return loop;
    }

    const std::vector<IfcElement>& elements_;
    std::vector<Wall> walls_;
    std::vector<std::array<std::optional<Cap>, 2>> caps_; // At the start, and at the end
    BimSpatialIndex index_;
};

} // namespace

std::vector<std::vector<Vec3>> JoinWalls(const std::vector<IfcElement>& elements) {
    return Joiner(elements).Run();
}

} // namespace spark3d::bim
