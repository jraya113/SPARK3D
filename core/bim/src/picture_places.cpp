#include "spark3d/bim/picture_places.hpp"

#include "spark3d/bim/site_parts.hpp"

#include "polygon.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <tuple>
#include <utility>

namespace spark3d::bim {

namespace {

double DistanceToEdge(const Loop& loop, const Point2& p) {
    double nearest = std::numeric_limits<double>::max();
    for (std::size_t i = 0; i < loop.size(); ++i) {
        const Point2& a = loop[i];
        const Point2& b = loop[(i + 1) % loop.size()];
        const double dx = b.x - a.x;
        const double dy = b.y - a.y;
        const double square = dx * dx + dy * dy;
        const double t = square > 0.0 ? std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / square, 0.0, 1.0) : 0.0;
        nearest = std::min(nearest, std::hypot(p.x - a.x - t * dx, p.y - a.y - t * dy));
    }
    return nearest;
}

bool IsInside(const Loop& loop, const Point2& p) {
    bool isIn = false;
    for (std::size_t i = 0, j = loop.size() - 1; i < loop.size(); j = i++) {
        const Point2& a = loop[i];
        const Point2& b = loop[j];
        if ((a.y > p.y) != (b.y > p.y) && p.x < (b.x - a.x) * (p.y - a.y) / (b.y - a.y) + a.x) {
            isIn = !isIn;
        }
    }
    return isIn;
}

Loop EdgeOf(const IfcElement& room) {
    Loop edge;
    if (room.form && !room.form->outline.empty()) {
        for (const auto& p : room.form->outline.front()) {
            edge.push_back({p.x, p.y});
        }
    }
    const auto& box = room.bounds;
    return edge.size() >= 3 ? edge : Loop{{box.min.x, box.min.y}, {box.max.x, box.min.y}, {box.max.x, box.max.y}, {box.min.x, box.max.y}};
}

/// Stands in the room as far as possible from where it looks. Nothing for a room without a floor
std::optional<EyePlace> PlaceIn(const IfcElement& room) {
    const auto& box = room.bounds;
    if (!(box.SizeX() > 0.1) || !(box.SizeY() > 0.1) || !(box.SizeZ() > 0.1)) {
        return std::nullopt;
    }
    constexpr int kSteps = 16;
    const Loop edge = EdgeOf(room);
    struct Spot {
        Point2 at;
        double free = 0.0; // To the nearest wall
    };
    std::vector<Spot> spots;
    for (int i = 0; i < kSteps; ++i) {
        for (int j = 0; j < kSteps; ++j) {
            const Point2 p{box.min.x + box.SizeX() * (i + 0.5) / kSteps, box.min.y + box.SizeY() * (j + 0.5) / kSteps};
            if (IsInside(edge, p)) {
                spots.push_back({p, DistanceToEdge(edge, p)});
            }
        }
    }
    if (spots.empty()) {
        return std::nullopt;
    }
    const auto widest = std::max_element(spots.begin(), spots.end(), [](const Spot& a, const Spot& b) { return a.free < b.free; });
    const double clear = std::min(0.4, 0.7 * widest->free);
    const Point2 middle = widest->at;
    Point2 eye = middle;
    double farthest = -1.0;
    for (const auto& spot : spots) {
        const double away = std::hypot(spot.at.x - middle.x, spot.at.y - middle.y);
        if (spot.free >= clear && away > farthest) {
            farthest = away;
            eye = spot.at;
        }
    }
    EyePlace place;
    place.room = room.name;
    const double height = box.min.z + std::min(kEyeHeight, 0.7 * box.SizeZ());
    place.eye = {eye.x, eye.y, height};
    place.target = farthest > 0.1 ? Vec3{middle.x, middle.y, height - 0.2} : Vec3{middle.x, middle.y + 1.0, height};
    return place;
}

} // namespace

std::vector<EyePlace> EyePlacesOf(const IfcDocument& building) {
    std::vector<EyePlace> out;
    std::optional<Aabb3> all;
    for (const auto& part : building.Elements()) {
        if (part.type == IfcElementType::Space || !(part.bounds.Volume() > 0.0) || part.discipline == IfcDiscipline::Site) {
            continue;
        }
        const auto& b = part.bounds;
        all = all ? Aabb3{{std::min(all->min.x, b.min.x), std::min(all->min.y, b.min.y), std::min(all->min.z, b.min.z)},
                          {std::max(all->max.x, b.max.x), std::max(all->max.y, b.max.y), std::max(all->max.z, b.max.z)}}
                  : b;
    }
    if (!all) {
        return out;
    }
    const double ground = GroundHeightOf(building);
    const auto heights = GroundOf(building);
    const Vec3 middle{(all->min.x + all->max.x) * 0.5, (all->min.y + all->max.y) * 0.5, 0.0};
    const double height = std::max(1.0, all->max.z - ground);
    const Vec3 eye{middle.x, middle.y, ground + kEyeHeight};
    using From = EyePlace::From;
    for (const auto& [from, x, y] : {std::tuple{From::MinusY, 0.0, -1.0}, std::tuple{From::PlusX, 1.0, 0.0}, std::tuple{From::PlusY, 0.0, 1.0}, std::tuple{From::MinusX, -1.0, 0.0}}) {
        const double half = x == 0.0 ? all->SizeY() * 0.5 : all->SizeX() * 0.5;
        const double wide = x == 0.0 ? all->SizeX() : all->SizeY();
        const double away = half + 0.9 * std::max(wide, 2.0 * height) + 2.0;
        // A little from the side, so that two walls are seen
        EyePlace place{from, {}, {}, {eye.x + x * away - y * 0.35 * away, eye.y + y * away + x * 0.35 * away, eye.z}, {middle.x, middle.y, ground + 0.45 * height}};
        place.eye.z = std::max(ground, heights(place.eye.x, place.eye.y)) + kEyeHeight;
        out.push_back(std::move(place));
    }
    for (const auto& part : building.Elements()) {
        if (part.type != IfcElementType::Space) {
            continue;
        }
        if (auto place = PlaceIn(part)) {
            const auto level = building.FindLevel(part.levelGlobalId);
            place->level = level ? level->name : std::string();
            out.push_back(std::move(*place));
        }
    }
    return out;
}

double GroundHeightOf(const IfcDocument& building) {
    constexpr double kStep = 0.15; // Up to the door
    std::optional<double> nearest;
    const auto take = [&nearest](double height) {
        if (std::isfinite(height) && (!nearest || std::abs(height) < std::abs(*nearest))) {
            nearest = height;
        }
    };
    for (const auto& part : building.Elements()) {
        if (part.type == IfcElementType::Door) {
            take(part.bounds.min.z);
        }
    }
    if (!nearest) {
        for (const auto& level : building.Levels()) {
            take(level.elevationMeters);
        }
    }
    double lowest = std::numeric_limits<double>::infinity();
    for (const auto& part : building.Elements()) {
        lowest = part.type != IfcElementType::Space && part.discipline != IfcDiscipline::Site && part.bounds.Volume() > 0.0 ? std::min(lowest, part.bounds.min.z) : lowest;
    }
    const double ground = nearest.value_or(0.0) - kStep;
    constexpr double kInGround = 0.005; // A building without a floor doesn't float.
    return std::isfinite(lowest) ? std::max(ground, lowest + kInGround) : ground;
}

} // namespace spark3d::bim
