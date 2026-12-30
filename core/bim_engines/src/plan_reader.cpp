#include "plan_reader.hpp"

#include "spark3d/bim/advanced_geometry.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <optional>
#include <set>

namespace spark3d::bim_engines {

namespace {

constexpr double kThinnest = 0.05;
constexpr double kThickest = 0.6;
constexpr double kShortest = 0.3;
constexpr double kHeight = 3.0; // A plan does not say how high its walls are

bool HasWord(const std::string& layer, const std::string& word) {
    std::string upper = layer;
    std::transform(upper.begin(), upper.end(), upper.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return upper.find(word) != std::string::npos;
}

bool IsAxis(const PlanLine& line) {
    return HasWord(line.layer, "GRID") || HasWord(line.layer, "AXIS");
}

double Length(const PlanLine& line) {
    return std::hypot(line.end.x - line.start.x, line.end.y - line.start.y);
}

/// The wall between two lines, if they can be its sides
std::optional<PlanWall> Between(const PlanLine& a, const PlanLine& b) {
    const double length = Length(a);
    const double ux = (a.end.x - a.start.x) / length;
    const double uy = (a.end.y - a.start.y) / length;
    const auto along = [&](const bim::Vec3& p) { return (p.x - a.start.x) * ux + (p.y - a.start.y) * uy; };
    const auto beside = [&](const bim::Vec3& p) { return (p.y - a.start.y) * ux - (p.x - a.start.x) * uy; };
    const double from = beside(b.start);
    const double to = beside(b.end);
    const double gap = (from + to) / 2.0;
    if (std::abs(from - to) > 0.005 || std::abs(gap) < kThinnest || std::abs(gap) > kThickest) {
        return std::nullopt;
    }
    const double begin = std::max(0.0, std::min(along(b.start), along(b.end)));
    const double end = std::min(length, std::max(along(b.start), along(b.end)));
    if (end - begin < std::max(kShortest, std::abs(gap))) {
        return std::nullopt;
    }
    const auto place = [&](double t) { return bim::Vec3{a.start.x + ux * t - uy * gap / 2.0, a.start.y + uy * t + ux * gap / 2.0, 0.0}; };
    return PlanWall{place(begin), place(end), std::abs(gap)};
}

std::string FreeId(const bim::IfcDocument& document, const std::string& start, int& number) {
    std::string id;
    do {
        id = start + std::to_string(++number);
    } while (document.FindElement(id));
    return id;
}

void AddWall(bim::IfcDocument& document, const PlanWall& wall, const bim::IfcLevel& level, const std::string& id) {
    const bool alongX = std::abs(wall.end.y - wall.start.y) < 1e-6;
    const bool alongY = std::abs(wall.end.x - wall.start.x) < 1e-6;
    if (!alongX && !alongY) {
        (void)bim::AdvancedGeometryBuilder::AddAngledWall(document, id, "Wall from plan", level.globalId, wall.start, wall.end, wall.thickness,
                                                          kHeight, "");
        return;
    }
    const double half = wall.thickness / 2.0;
    bim::IfcElement element;
    element.globalId = id;
    element.name = "Wall from plan";
    element.type = bim::IfcElementType::Wall;
    element.levelGlobalId = level.globalId;
    element.bounds = {{std::min(wall.start.x, wall.end.x) - (alongY ? half : 0.0), std::min(wall.start.y, wall.end.y) - (alongX ? half : 0.0),
                       level.elevationMeters},
                      {std::max(wall.start.x, wall.end.x) + (alongY ? half : 0.0), std::max(wall.start.y, wall.end.y) + (alongX ? half : 0.0),
                       level.elevationMeters + kHeight}};
    document.AddElement(element);
}

} // namespace

std::vector<PlanWall> FindWalls(const std::vector<PlanLine>& lines) {
    // The closest pairs first, so that a line does not become a wall with the line across a corridor
    struct Pair {
        std::size_t a;
        std::size_t b;
        PlanWall wall;
    };
    std::vector<Pair> pairs;
    for (std::size_t a = 0; a < lines.size(); ++a) {
        if (Length(lines[a]) < kShortest) {
            continue;
        }
        for (std::size_t b = a + 1; b < lines.size(); ++b) {
            if (Length(lines[b]) < kShortest) {
                continue;
            }
            if (const auto wall = Between(lines[a], lines[b])) {
                pairs.push_back({a, b, *wall});
            }
        }
    }
    std::stable_sort(pairs.begin(), pairs.end(), [](const Pair& x, const Pair& y) { return x.wall.thickness < y.wall.thickness; });

    // A long side can belong to several short walls, but a line is on one side of a wall only
    std::vector<double> thickness(lines.size(), 0.0);
    std::vector<PlanWall> out;
    for (const auto& pair : pairs) {
        const auto fits = [&](std::size_t line) {
            return thickness[line] == 0.0 || std::abs(thickness[line] - pair.wall.thickness) < 0.005;
        };
        if (fits(pair.a) && fits(pair.b)) {
            thickness[pair.a] = pair.wall.thickness;
            thickness[pair.b] = pair.wall.thickness;
            out.push_back(pair.wall);
        }
    }
    return out;
}

std::size_t AddPlan(bim::IfcDocument& document, const std::vector<PlanLine>& lines) {
    if (document.Levels().empty()) {
        document.AddLevel({"LVL_1", "Level 1", 0.0});
    }
    const bim::IfcLevel level = *std::min_element(document.Levels().begin(), document.Levels().end(), [](const auto& a, const auto& b) {
        return a.elevationMeters < b.elevationMeters;
    });

    const bool named = std::any_of(lines.begin(), lines.end(), [](const PlanLine& line) { return HasWord(line.layer, "WALL"); });
    std::vector<PlanLine> sides;
    std::size_t added = 0;
    int axis = 0;
    for (const auto& line : lines) {
        if (IsAxis(line)) {
            std::set<std::string> labels;
            for (const auto& known : document.GridLines()) {
                labels.insert(known.label);
            }
            std::string label;
            do {
                label = std::to_string(++axis);
            } while (labels.contains(label));
            document.AddGridLine({label, line.start, line.end});
            ++added;
        } else if (!named || HasWord(line.layer, "WALL")) {
            sides.push_back(line);
        }
    }
    int number = 0;
    for (const auto& wall : FindWalls(sides)) {
        AddWall(document, wall, level, FreeId(document, "PLAN_WALL_", number));
        ++added;
    }
    return added;
}

} // namespace spark3d::bim_engines
