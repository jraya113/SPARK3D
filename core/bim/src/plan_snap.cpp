#include "spark3d/bim/plan_snap.hpp"

#include "part_shape.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <numbers>

namespace spark3d::bim {

namespace {

double Away(const Vec3& a, const Vec3& b) {
    return std::hypot(a.x - b.x, a.y - b.y);
}

/// The nearest of the points within `reach`
std::optional<Vec3> Nearest(const std::vector<Vec3>& points, const Vec3& to, double reach) {
    std::optional<Vec3> out;
    for (const auto& each : points) {
        if (const double away = Away(each, to); away <= reach) {
            reach = away;
            out = each;
        }
    }
    return out;
}

/// The point of the line that is closest
Vec3 Foot(const FlatLine& line, const Vec3& p, bool endless) {
    const double dx = line.to.x - line.from.x;
    const double dy = line.to.y - line.from.y;
    const double square = dx * dx + dy * dy;
    double at = square > 0.0 ? ((p.x - line.from.x) * dx + (p.y - line.from.y) * dy) / square : 0.0;
    at = endless ? at : std::clamp(at, 0.0, 1.0);
    return {line.from.x + at * dx, line.from.y + at * dy, p.z};
}

/// Where two endless lines cross. Nothing when they are almost parallel.
std::optional<Vec3> CrossingOf(const FlatLine& a, const FlatLine& b) {
    const Vec3 u{a.to.x - a.from.x, a.to.y - a.from.y, 0.0};
    const Vec3 v{b.to.x - b.from.x, b.to.y - b.from.y, 0.0};
    const double cross = u.x * v.y - u.y * v.x;
    if (std::abs(cross) < 0.02 * std::hypot(u.x, u.y) * std::hypot(v.x, v.y)) {
        return std::nullopt;
    }
    const double at = ((b.from.x - a.from.x) * v.y - (b.from.y - a.from.y) * v.x) / cross;
    return Vec3{a.from.x + at * u.x, a.from.y + at * u.y, a.from.z};
}

double Rounded(double value, double step) {
    return step > 0.0 ? std::round(value / step) * step : value;
}

} // namespace

Vec3 AtLength(const Vec3& from, const Vec3& to, double length) {
    const double away = Away(from, to);
    if (length <= 0.0 || away <= 0.0) {
        return to;
    }
    return {from.x + (to.x - from.x) * length / away, from.y + (to.y - from.y) * length / away, to.z};
}

PlanSnap::PlanSnap(const IfcDocument& building, std::string_view level, const std::set<std::string>& without) {
    if (const auto known = building.FindLevel(level)) {
        height_ = known->elevationMeters;
    }
    const auto flat = [this](const Vec3& p) { return Vec3{p.x, p.y, height_}; };
    for (const auto& part : building.Elements()) {
        const bool isOpening = part.type == IfcElementType::Door || part.type == IfcElementType::Window;
        if (part.levelGlobalId != level || isOpening || part.type == IfcElementType::Space || without.contains(part.globalId)) {
            continue;
        }
        const auto form = FormOf(part);
        if (!form) {
            const auto& b = part.bounds;
            for (const auto& corner : {b.min, b.max, Vec3{b.min.x, b.max.y, 0.0}, Vec3{b.max.x, b.min.y, 0.0}}) {
                corners_.push_back(flat(corner));
            }
            continue;
        }
        if (form->line.size() == 2) {
            lines_.push_back({flat(form->line[0]), flat(form->line[1])});
            ends_.push_back(lines_.back().from);
            ends_.push_back(lines_.back().to);
        }
        auto edges = form->footprint.empty() ? std::vector<Vec3>{} : form->footprint.front();
        if (edges.empty() && form->line.size() == 2) {
            edges = StraightFootprint(part.type, *form);
        } else if (edges.empty() && !form->outline.empty()) {
            edges = form->outline.front();
        }
        std::transform(edges.begin(), edges.end(), std::back_inserter(corners_), flat);
        if (part.type == IfcElementType::Column || part.type == IfcElementType::Footing) {
            ends_.push_back(flat(part.bounds.Center())); // Beams go from the middle of one column to the next.
        }
    }
    for (const auto& axis : building.GridLines()) {
        lines_.push_back({flat(axis.start), flat(axis.end)});
    }
}

std::optional<Vec3> PlanSnap::CrossingNear(const Vec3& pointed, double reach) const {
    std::vector<const FlatLine*> close;
    for (const auto& line : lines_) {
        if (Away(Foot(line, pointed, false), pointed) <= reach) {
            close.push_back(&line);
        }
    }
    std::vector<Vec3> crossings;
    for (std::size_t i = 0; i < close.size(); ++i) {
        for (std::size_t j = i + 1; j < close.size(); ++j) {
            if (const auto at = CrossingOf(*close[i], *close[j])) {
                crossings.push_back(*at);
            }
        }
    }
    return Nearest(crossings, pointed, reach);
}

std::optional<SnapPoint> PlanSnap::PlaceNear(const Vec3& pointed, double reach) const {
    if (const auto end = Nearest(ends_, pointed, reach)) {
        return SnapPoint{*end, SnapKind::End, {}};
    }
    if (const auto crossing = CrossingNear(pointed, reach)) {
        return SnapPoint{*crossing, SnapKind::Crossing, {}};
    }
    if (const auto corner = Nearest(corners_, pointed, reach)) {
        return SnapPoint{*corner, SnapKind::Corner, {}};
    }
    std::vector<Vec3> middles;
    for (const auto& line : lines_) {
        middles.push_back({(line.from.x + line.to.x) / 2.0, (line.from.y + line.to.y) / 2.0, height_});
    }
    if (const auto middle = Nearest(middles, pointed, reach)) {
        return SnapPoint{*middle, SnapKind::Middle, {}};
    }
    return std::nullopt;
}

std::optional<SnapPoint> PlanSnap::InLine(const Vec3& pointed, double reach, double step, const std::optional<Vec3>& from) const {
    // The direction from the start of the line, and the ends that lie straight below or beside the place
    std::optional<FlatLine> way;
    if (from && Away(*from, pointed) > reach) {
        constexpr double kTurn = std::numbers::pi / 4.0;
        const double angle = std::round(std::atan2(pointed.y - from->y, pointed.x - from->x) / kTurn) * kTurn;
        const FlatLine line{*from, {from->x + std::cos(angle), from->y + std::sin(angle), height_}};
        if (Away(Foot(line, pointed, true), pointed) <= reach) {
            way = line;
        }
    }
    std::array<std::optional<Vec3>, 2> beside; // With the same X, and with the same Y
    std::array<double, 2> least{reach, reach};
    const auto look = [&](const Vec3& end) {
        const std::array away{std::abs(end.x - pointed.x), std::abs(end.y - pointed.y)};
        for (std::size_t i = 0; i < 2; ++i) {
            if (away[i] <= least[i]) {
                least[i] = away[i];
                beside[i] = end;
            }
        }
    };
    std::for_each(ends_.begin(), ends_.end(), look);
    const auto through = [](const Vec3& end, bool upright) { return FlatLine{end, {end.x + (upright ? 0.0 : 1.0), end.y + (upright ? 1.0 : 0.0), end.z}}; };

    if (way) {
        for (std::size_t i = 0; i < 2; ++i) {
            const auto at = beside[i] ? CrossingOf(*way, through(*beside[i], i == 0)) : std::nullopt;
            if (at && Away(*at, pointed) <= 1.5 * reach) {
                return SnapPoint{*at, SnapKind::Straight, {{*from, *at}, {*beside[i], *at}}};
            }
        }
        const Vec3 foot = Foot(*way, pointed, true);
        const Vec3 at = AtLength(*from, foot, Rounded(Away(*from, foot), step));
        return SnapPoint{at, SnapKind::Straight, {{*from, at}}};
    }
    if (!beside[0] && !beside[1]) {
        return std::nullopt;
    }
    SnapPoint out{{beside[0] ? beside[0]->x : Rounded(pointed.x, step), beside[1] ? beside[1]->y : Rounded(pointed.y, step), height_}, SnapKind::Straight, {}};
    for (const auto& each : beside) {
        if (each) {
            out.helpers.push_back({*each, out.at});
        }
    }
    return out;
}

std::optional<SnapPoint> PlanSnap::OnLine(const Vec3& pointed, double reach, double step) const {
    std::optional<SnapPoint> out;
    for (const auto& line : lines_) {
        const Vec3 foot = Foot(line, pointed, false);
        if (const double away = Away(foot, pointed); away <= reach) {
            reach = away;
            const double length = Away(line.from, line.to);
            out = SnapPoint{AtLength(line.from, line.to, std::clamp(Rounded(Away(line.from, foot), step), std::min(step, length), length)), SnapKind::OnLine, {}};
        }
    }
    return out;
}

SnapPoint PlanSnap::Find(const Vec3& pointed, double reach, double step, const std::optional<Vec3>& from) const {
    const Vec3 at{pointed.x, pointed.y, height_};
    if (auto place = PlaceNear(at, reach)) {
        return *place;
    }
    // A line that is drawn straight on, up to a wall that is there
    if (from) {
        if (const auto straight = InLine(at, reach, 0.0, from); straight && straight->helpers.front().from == *from) {
            for (const auto& line : lines_) {
                const auto meets = CrossingOf({*from, straight->at}, line);
                if (meets && Away(*meets, at) <= reach && Away(Foot(line, *meets, false), *meets) < 1e-9) {
                    return {*meets, SnapKind::OnLine, {{*from, *meets}}};
                }
            }
        }
    }
    if (auto on = OnLine(at, reach, step)) {
        return *on;
    }
    if (auto straight = InLine(at, reach, step, from)) {
        return *straight;
    }
    if (from) {
        return {AtLength(*from, at, Rounded(Away(*from, at), step)), SnapKind::None, {}};
    }
    return {{Rounded(at.x, step), Rounded(at.y, step), height_}, SnapKind::None, {}};
}

} // namespace spark3d::bim
