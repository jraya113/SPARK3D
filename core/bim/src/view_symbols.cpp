// What a plan or a section shows beside the shapes: door swings, stair arrows, names, marks, axes and levels.
#include "view_parts.hpp"

#include "part_shape.hpp"
#include "polygon.hpp"
#include "spark3d/bim/drawing_2d.hpp"
#include "spark3d/bim/part_form.hpp"
#include "spark3d/bim/part_marks.hpp"
#include "special_shapes.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <numbers>
#include <set>

namespace spark3d::bim {

namespace {

using Kind = ViewOfBuilding::Kind;
using Style = ViewLine::Style;

std::string PropertyOf(const IfcElement& part, const char* name) {
    const auto found = part.properties.find(name);
    return found == part.properties.end() ? std::string() : found->second;
}

constexpr double kTwoLines = 9.0; // Room for the name of a level above its height, in mm on the paper

/// About how wide a text of 2.5 mm is on the paper
double WidthOf(const std::string& text) {
    const auto letters = std::count_if(text.begin(), text.end(), [](char c) { return (static_cast<unsigned char>(c) & 0xC0U) != 0x80U; });
    return 1.65 * static_cast<double>(letters);
}

std::string HeightText(double z, bool imperial) {
    if (imperial) {
        return (z < 0.0 ? "-" : "+") + Drawing2DGenerator::FormatLength(std::abs(z), DrawingUnitSystem::Imperial);
    }
    char text[48];
    std::snprintf(text, sizeof text, "%+.3f", std::abs(z) < 5e-4 ? 0.0 : z);
    return text;
}

/// Beside an elevation or a section
struct LevelNames {
    bool inOneLine = false; // Name and height, because the levels are close together on the paper
    double wide = 0.0;      // The longest one, in mm on the paper

    /// Where the lines of the levels end, in mm on the paper from the building
    [[nodiscard]] double Reach() const { return std::max(34.0, 12.0 + wide); }
};

LevelNames NamesOf(const IfcDocument& building, double scale, bool imperial) {
    std::vector<double> heights;
    std::transform(building.Levels().begin(), building.Levels().end(), std::back_inserter(heights), [](const auto& level) { return level.elevationMeters; });
    std::sort(heights.begin(), heights.end());
    LevelNames out;
    for (std::size_t i = 1; i < heights.size(); ++i) {
        out.inOneLine = out.inOneLine || (heights[i] - heights[i - 1]) * 1000.0 / scale < kTwoLines;
    }
    for (const auto& level : building.Levels()) {
        const std::string height = HeightText(level.elevationMeters, imperial);
        out.wide = std::max(out.wide, out.inOneLine ? WidthOf(level.name + "  " + height) : std::max(WidthOf(level.name), WidthOf(height)));
    }
    return out;
}

class SymbolMaker {
public:
    SymbolMaker(const ViewFacts& facts, BuildingPicture& picture) : facts_(facts), picture_(picture) {}

    void Add() {
        const auto& view = facts_.view;
        if (!facts_.turn.IsUpright()) {
            for (const auto* part : facts_.parts) {
                if (part->levelGlobalId == view.level && view.kind == Kind::Plan) {
                    AddSwing(*part);
                    AddClimb(*part);
                }
            }
            if (view.rooms) {
                AddRooms();
            }
        }
        if (view.marks && view.kind != Kind::Ceiling) {
            AddMarks();
        }
        if (view.grids) {
            facts_.turn.IsUpright() ? AddUprightAxes() : AddAxes();
        }
    }

private:
    /// A length on the paper, in mm
    [[nodiscard]] double Paper(double mm) const { return mm * facts_.view.scale / 1000.0; }

    void Line(const std::string& part, const Point2& from, const Point2& to, Style style) { picture_.lines.push_back({part, from, to, style}); }

    void AddSwing(const IfcElement& door) {
        const auto form = door.type == IfcElementType::Door ? SimpleFormOf(door) : std::nullopt;
        const auto line = form ? PlanLineOf(*form) : std::nullopt;
        if (!line) {
            return;
        }
        const bool atEnd = PropertyOf(door, kHinge) == "end";
        const double side = PropertyOf(door, kOpens) == "right" ? -1.0 : 1.0;
        constexpr double kTwoLeaves = 1.3; // From this width on, a door has two of them.
        if (line->length >= kTwoLeaves) {
            AddLeaf(door.globalId, *line, false, side, line->length * 0.5);
            AddLeaf(door.globalId, *line, true, side, line->length * 0.5);
        } else {
            AddLeaf(door.globalId, *line, atEnd, side, line->length);
        }
    }

    void AddLeaf(const std::string& id, const PlanLine& line, bool atEnd, double side, double length) {
        const double from = atEnd ? line.length : 0.0;
        const double to = atEnd ? line.length - length : length;
        const Point2 hinge = line.At(from, 0.0);
        const Point2 tip = line.At(from, side * length);
        constexpr double kThick = 0.04;
        const Point2 inner = line.At(from + (atEnd ? -kThick : kThick), 0.0);
        const Point2 innerTip = line.At(from + (atEnd ? -kThick : kThick), side * length);
        Line(id, hinge, tip, Style::Fine);
        Line(id, tip, innerTip, Style::Fine);
        Line(id, innerTip, inner, Style::Fine);
        const Point2 closed = line.At(to, 0.0);
        const double open = std::atan2(tip.y - hinge.y, tip.x - hinge.x);
        const double shut = std::atan2(closed.y - hinge.y, closed.x - hinge.x);
        const bool shutFirst = std::remainder(open - shut, 2.0 * std::numbers::pi) > 0.0;
        picture_.arcs.push_back({id, hinge, length, shutFirst ? shut : open, std::numbers::pi * 0.5});
    }

    /// The way up a stair or a ramp
    void AddClimb(const IfcElement& part) {
        const bool isStair = part.type == IfcElementType::Stair;
        if ((!isStair && part.type != IfcElementType::Ramp) || !part.form) {
            return;
        }
        const Climb climb = ClimbOf(*part.form, isStair);
        if (climb.flights.empty()) {
            return;
        }
        Point2 last;
        Point2 before;
        for (std::size_t i = 0; i < climb.flights.size(); ++i) {
            const Point2 from{climb.flights[i].start.x, climb.flights[i].start.y};
            const Point2 to{climb.flights[i].end.x, climb.flights[i].end.y};
            if (i > 0) {
                Line(part.globalId, last, from, Style::Fine);
            }
            Line(part.globalId, from, to, Style::Fine);
            before = from;
            last = to;
        }
        AddArrow(part.globalId, before, last);
        const Point2 first{climb.flights.front().start.x, climb.flights.front().start.y};
        const Point2 next{climb.flights.front().end.x, climb.flights.front().end.y};
        const double length = std::max(1e-9, std::hypot(next.x - first.x, next.y - first.y));
        const Point2 back{first.x - (next.x - first.x) / length * Paper(3.0), first.y - (next.y - first.y) / length * Paper(3.0)};
        picture_.texts.push_back({part.globalId, back, {"UP"}, 2.5, ViewText::Frame::None});
    }

    void AddArrow(const std::string& id, const Point2& from, const Point2& to) {
        const double length = std::hypot(to.x - from.x, to.y - from.y);
        if (length < 1e-9) {
            return;
        }
        const Point2 way{(to.x - from.x) / length, (to.y - from.y) / length};
        for (const double side : {-1.0, 1.0}) {
            const double back = Paper(2.5);
            Line(id, to, {to.x - way.x * back - way.y * side * back * 0.4, to.y - way.y * back + way.x * side * back * 0.4}, Style::Fine);
        }
    }

    void AddRooms() {
        for (const auto& room : facts_.building.Elements()) {
            if (room.type != IfcElementType::Space || room.levelGlobalId != facts_.view.level) {
                continue;
            }
            std::vector<Loop> loops;
            if (room.form && !room.form->outline.empty()) {
                for (const auto& edge : room.form->outline) {
                    Loop loop;
                    for (const auto& p : edge) {
                        loop.push_back({p.x, p.y});
                    }
                    loops.push_back(std::move(loop));
                }
            } else {
                const auto& box = room.bounds;
                loops.push_back({{box.min.x, box.min.y}, {box.max.x, box.min.y}, {box.max.x, box.max.y}, {box.min.x, box.max.y}});
            }
            double area = std::abs(AreaOf(loops.front()));
            for (std::size_t i = 1; i < loops.size(); ++i) {
                area -= std::abs(AreaOf(loops[i]));
            }
            picture_.texts.push_back({room.globalId, TextPlace(loops, room.name), {room.name, AreaText(area)}, 3.5, ViewText::Frame::None});
        }
    }

    /// Whether the line from a to b is inside from end to end
    static bool IsWhole(const std::vector<Loop>& loops, const Point2& a, const Point2& b) {
        double sum = 0.0;
        for (const auto& [from, to] : InsideOf(loops, a, b)) {
            sum += to - from;
        }
        constexpr double kNearlyAll = 0.999;
        return sum > kNearlyAll;
    }

    /// Close to the middle of the room, but not on a stair or a column where the room is large enough
    [[nodiscard]] Point2 TextPlace(const std::vector<Loop>& loops, const std::string& name) const {
        const Point2 middle = InnerPlace(loops);
        const double width = Paper(1.4 * static_cast<double>(std::max<std::size_t>(name.size(), 8)));
        const double height = Paper(6.5);
        const auto isFree = [&](const Point2& at) {
            for (const auto* part : facts_.parts) {
                const bool stands = part->type == IfcElementType::Stair || part->type == IfcElementType::Ramp || part->type == IfcElementType::Column;
                const auto& box = part->bounds;
                if (stands && part->levelGlobalId == facts_.view.level && at.x + width > box.min.x && at.x - width < box.max.x && at.y + height > box.min.y &&
                    at.y - height < box.max.y) {
                    return false;
                }
            }
            return true;
        };
        if (isFree(middle)) {
            return middle;
        }
        const auto isInside = [&](const Point2& at) {
            return IsWhole(loops, {at.x - width, at.y - height}, {at.x + width, at.y + height}) && IsWhole(loops, {at.x - width, at.y + height}, {at.x + width, at.y - height});
        };
        constexpr int kSteps = 24;
        Point2 low = loops.front().front();
        Point2 high = low;
        for (const auto& p : loops.front()) {
            low = {std::min(low.x, p.x), std::min(low.y, p.y)};
            high = {std::max(high.x, p.x), std::max(high.y, p.y)};
        }
        Point2 best = middle;
        double nearest = 1e300;
        for (int i = 1; i < kSteps * kSteps; ++i) {
            const Point2 at{low.x + (high.x - low.x) * (i % kSteps) / kSteps, low.y + (high.y - low.y) * (i / kSteps) / kSteps};
            const double away = std::hypot(at.x - middle.x, at.y - middle.y);
            if (away < nearest && isFree(at) && isInside(at)) {
                nearest = away;
                best = at;
            }
        }
        return best;
    }

    [[nodiscard]] std::string AreaText(double area) const {
        constexpr double kSquareFeet = 10.7639104167;
        char text[48];
        if (facts_.view.imperial) {
            std::snprintf(text, sizeof text, "%.0f sq ft", area * kSquareFeet);
        } else {
            std::snprintf(text, sizeof text, "%.2f m\xC2\xB2", area);
        }
        return text;
    }

    /// The center of the area when it is inside, or else the middle of the largest triangle
    static Point2 InnerPlace(const std::vector<Loop>& loops) {
        std::vector<Point2> points;
        for (const auto& loop : loops) {
            points.insert(points.end(), loop.begin(), loop.end());
        }
        double sum = 0.0;
        double largest = 0.0;
        Point2 center;
        Point2 inTriangle = points.front();
        for (const auto& t : TrianglesOf(loops)) {
            const Point2& a = points[t[0]];
            const Point2& b = points[t[1]];
            const Point2& c = points[t[2]];
            const double area = AreaOf(Loop{a, b, c});
            const Point2 middle{(a.x + b.x + c.x) / 3.0, (a.y + b.y + c.y) / 3.0};
            center = {center.x + middle.x * area, center.y + middle.y * area};
            sum += area;
            if (area > largest) {
                largest = area;
                inTriangle = middle;
            }
        }
        if (sum <= 0.0) {
            return inTriangle;
        }
        center = {center.x / sum, center.y / sum};
        const auto through = InsideOf(loops, {center.x - 1e-3, center.y}, {center.x + 1e-3, center.y});
        return through.empty() ? inTriangle : center;
    }

    void AddMarks() {
        const auto marks = MarksOf(facts_.building);
        for (const auto* part : facts_.parts) {
            const auto mark = marks.find(part->globalId);
            if (mark == marks.end() || (!facts_.turn.IsUpright() && part->levelGlobalId != facts_.view.level)) {
                continue;
            }
            const auto frame = part->type == IfcElementType::Door ? ViewText::Frame::Circle : ViewText::Frame::Box;
            const auto form = SimpleFormOf(*part);
            const auto line = form ? PlanLineOf(*form) : std::nullopt;
            Point2 at = facts_.turn.OnSheet({(part->bounds.min.x + part->bounds.max.x) * 0.5, (part->bounds.min.y + part->bounds.max.y) * 0.5,
                                             (part->bounds.min.z + part->bounds.max.z) * 0.5});
            if (facts_.turn.IsUpright()) {
                if (!IsSeen(part->globalId)) {
                    continue;
                }
            } else if (line) { // On the side where the door does not swing
                const bool swingsLeft = part->type == IfcElementType::Door && PropertyOf(*part, kOpens) != "right";
                const double away = form->width * 0.5 + Paper(5.5);
                at = line->At(line->length * 0.5, swingsLeft ? -away : away);
            }
            picture_.texts.push_back({part->globalId, at, {mark->second}, 2.5, frame});
        }
    }

    [[nodiscard]] bool IsSeen(const std::string& id) const {
        return std::any_of(picture_.lines.begin(), picture_.lines.end(), [&](const ViewLine& line) { return line.part == id; });
    }

    void AddAxes() {
        const Point2 low = picture_.low;
        const Point2 high = picture_.high;
        for (const auto& grid : facts_.building.GridLines()) {
            Point2 from = facts_.turn.OnSheet(grid.start);
            Point2 to = facts_.turn.OnSheet(grid.end);
            const double length = std::hypot(to.x - from.x, to.y - from.y);
            if (length < 1e-6) {
                continue;
            }
            picture_.holds.push_back({kGridPart, grid.label, from, to});
            const Point2 way{(to.x - from.x) / length, (to.y - from.y) / length};
            // Both ends go beyond the building.
            double first = 0.0;
            double last = length;
            for (const auto& corner : {low, Point2{high.x, low.y}, high, Point2{low.x, high.y}}) {
                const double along = (corner.x - from.x) * way.x + (corner.y - from.y) * way.y;
                first = std::min(first, along);
                last = std::max(last, along);
            }
            first -= Paper(kBeyond);
            last += Paper(6.0);
            to = {from.x + way.x * last, from.y + way.y * last};
            from = {from.x + way.x * first, from.y + way.y * first};
            Line(kGridPart, from, to, Style::Axis);
            const Point2 bubble{from.x - way.x * Paper(kBubble), from.y - way.y * Paper(kBubble)};
            picture_.texts.push_back({kGridPart, bubble, {grid.label}, 3.5, ViewText::Frame::Circle});
        }
    }

    void AddUprightAxes() {
        const Point2 low = picture_.low;
        const Point2 high = picture_.high;
        for (const auto& grid : facts_.building.GridLines()) {
            const Vec3 from = facts_.turn.At(grid.start);
            const Vec3 to = facts_.turn.At(grid.end);
            if (std::abs(to.x - from.x) > 0.01 * std::abs(to.z - from.z)) {
                continue; // It does not point at the viewer.
            }
            picture_.holds.push_back({kGridPart, grid.label, {from.x, low.y}, {from.x, high.y}});
            const double top = high.y + Paper(12.0);
            Line(kGridPart, {from.x, low.y - Paper(6.0)}, {from.x, top}, Style::Axis);
            picture_.texts.push_back({kGridPart, {from.x, top + Paper(kBubble)}, {grid.label}, 3.5, ViewText::Frame::Circle});
        }
        // Levels that are close together on the paper get their name and height in one line, or none.
        std::vector<double> heights;
        std::transform(facts_.building.Levels().begin(), facts_.building.Levels().end(), std::back_inserter(heights), [](const auto& level) { return level.elevationMeters; });
        std::sort(heights.begin(), heights.end());
        const LevelNames names = NamesOf(facts_.building, facts_.view.scale, facts_.view.imperial);
        std::set<double> named;
        for (const double z : heights) {
            if (named.empty() || !names.inOneLine || z - *named.rbegin() >= Paper(kOneLine)) {
                named.insert(z);
            }
        }
        // All names begin behind the triangles, however long they are.
        const double middle = high.x + Paper(std::max(22.5, 11.0 + names.wide * 0.5));
        for (const auto& level : facts_.building.Levels()) {
            const double z = level.elevationMeters;
            picture_.holds.push_back({kLevelPart, level.globalId, {low.x, z}, {high.x, z}});
            const double end = high.x + Paper(names.Reach());
            Line(kLevelPart, {low.x - Paper(6.0), z}, {end, z}, Style::Axis);
            // A small triangle that stands on the line
            const Point2 tip{high.x + Paper(8.0), z};
            const double size = Paper(2.0);
            Line(kLevelPart, tip, {tip.x - size, z + size * 1.5}, Style::Fine);
            Line(kLevelPart, {tip.x - size, z + size * 1.5}, {tip.x + size, z + size * 1.5}, Style::Fine);
            Line(kLevelPart, {tip.x + size, z + size * 1.5}, tip, Style::Fine);
            if (names.inOneLine && named.contains(z)) {
                picture_.texts.push_back({kLevelPart, {middle, z + Paper(2.2)}, {level.name + "  " + HeightText(z, facts_.view.imperial)}, 2.5, ViewText::Frame::None});
            } else if (named.contains(z)) {
                picture_.texts.push_back({kLevelPart, {middle, z + Paper(4.5)}, {level.name, HeightText(z, facts_.view.imperial)}, 2.5, ViewText::Frame::None});
            }
        }
    }

    static constexpr double kOneLine = 4.2;
    static constexpr double kBubble = 4.5;  // Radius of the circle around the name of an axis, in mm on the paper
    static constexpr double kBeyond = 36.0; // How far axes go beyond a plan, which leaves room for dimensions

    const ViewFacts& facts_;
    BuildingPicture& picture_;
};

} // namespace

double LevelNamesReach(const IfcDocument& building, double scale, bool imperial) {
    return NamesOf(building, scale, imperial).Reach();
}

void AddSymbols(const ViewFacts& facts, BuildingPicture& picture) {
    SymbolMaker(facts, picture).Add();
}

} // namespace spark3d::bim
