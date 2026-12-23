// Center lines by hand, lines on the sheet, revision clouds and the notes of a flat pattern
#include "painter.hpp"

#include "spark3d/drawing/arrange.hpp"
#include "spark3d/drawing/dimensions.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>

namespace spark3d::drawing {

using namespace detail;

namespace {

constexpr double kPast = 2.5; // Of a center line past what it belongs to

/// The circle through three points, or nothing when they are in line.
struct Circle {
    Vec2 center{};
    double radius = 0.0;
};
std::optional<Circle> Through(const Vec2& a, const Vec2& b, const Vec2& c) {
    const Vec2 one = Sub(b, a);
    const Vec2 two = Sub(c, a);
    const double turn = 2.0 * Cross(one, two);
    if (std::abs(turn) < 1.0e-9 * std::max(Dot(one, one), Dot(two, two))) {
        return std::nullopt;
    }
    const Vec2 way{(two.v * Dot(one, one) - one.v * Dot(two, two)) / turn, (one.u * Dot(two, two) - two.u * Dot(one, one)) / turn};
    return Circle{Add(a, way), Length(way)};
}

void DrawCross(Painter& paint, const Vec2& at, double reach) {
    paint.Line(Pen::Center, {at.u - reach, at.v}, {at.u + reach, at.v});
    paint.Line(Pen::Center, {at.u, at.v - reach}, {at.u, at.v + reach});
}

void DrawPast(Painter& paint, const Vec2& from, const Vec2& to) {
    const Vec2 past = Mul(Unit(Sub(to, from)), kPast);
    paint.Line(Pen::Center, Sub(from, past), Add(to, past));
}

/// All in mm on the sheet, with the radius of each hole
void DrawHoleCircle(Painter& paint, const Vec2& center, double radius, const std::vector<std::pair<Vec2, double>>& holes) {
    paint.Draw(Pen::Center, Arc(center, radius, 0.0, 2.0 * kPi));
    DrawCross(paint, center, 3.0);
    for (const auto& [at, size] : holes) {
        const Vec2 way = Mul(Unit(Sub(at, center)), size + kPast);
        paint.Line(Pen::Center, Sub(at, way), Add(at, way));
    }
}

/// Midway between two lines, as long as they reach.
void DrawMidway(Painter& paint, const AnchorPlace& a, const AnchorPlace& b) {
    const Vec2 one = Unit(Sub(a.to, a.from));
    Vec2 two = Unit(Sub(b.to, b.from));
    if (Dot(one, two) < 0.0) {
        two = Mul(two, -1.0);
    }
    const Vec2 along = Unit(Add(one, two));
    Vec2 origin = Middle(a.from, b.from);
    const double turn = Cross(one, two);
    if (std::abs(turn) > 1.0e-6) { // Through the place where they would meet
        origin = Add(a.from, Mul(one, Cross(Sub(b.from, a.from), two) / turn));
    } else {
        // The middle of the distance across, wherever the two lines begin.
        const Vec2 across = Left(along);
        origin = Add(a.from, Mul(across, 0.5 * Dot(Sub(b.from, a.from), across)));
    }
    double low = std::numeric_limits<double>::max();
    double high = std::numeric_limits<double>::lowest();
    for (const auto& p : {a.from, a.to, b.from, b.to}) {
        low = std::min(low, Dot(Sub(p, origin), along));
        high = std::max(high, Dot(Sub(p, origin), along));
    }
    DrawPast(paint, Add(origin, Mul(along, low)), Add(origin, Mul(along, high)));
}

/// A triangle with the name of a revision.
void DrawTag(Painter& paint, const Vec2& at, const std::string& text) {
    constexpr double kSize = 5.0; // From the middle to a corner
    const double size = std::max(kSize, 1.1 * TextWidth(text, kTextHeight) + 1.5);
    const std::array corners{Polar(at, size, 0.5 * kPi), Polar(at, size, 7.0 / 6.0 * kPi), Polar(at, size, 11.0 / 6.0 * kPi)};
    for (std::size_t i = 0; i < corners.size(); ++i) {
        paint.Line(Pen::Thin, corners[i], corners[(i + 1) % corners.size()]);
    }
    paint.Text(text, {at.u, at.v - 0.4 * kTextHeight}, kTextHeight, Align::Center);
}

void DrawCloud(Painter& paint, const Vec2& a, const Vec2& b) {
    constexpr double kChord = 8.0;
    constexpr double kSweep = 0.75 * kPi;
    const Vec2 low{std::min(a.u, b.u), std::min(a.v, b.v)};
    const Vec2 high{std::max(a.u, b.u), std::max(a.v, b.v)};
    const std::array corners{low, Vec2{high.u, low.v}, high, Vec2{low.u, high.v}};
    for (std::size_t i = 0; i < corners.size(); ++i) {
        const Vec2 from = corners[i];
        const Vec2 way = Sub(corners[(i + 1) % corners.size()], from);
        const int count = std::max(1, static_cast<int>(std::lround(Length(way) / kChord)));
        const double chord = Length(way) / count;
        if (chord < 1.0e-6) {
            continue;
        }
        const double radius = 0.5 * chord / std::sin(0.5 * kSweep);
        for (int k = 0; k < count; ++k) { // Around the area with the bows to the outside
            const Vec2 start = Add(from, Mul(way, static_cast<double>(k) / count));
            const Vec2 center = Add(Add(start, Mul(Unit(way), 0.5 * chord)), Mul(Left(Unit(way)), radius * std::cos(0.5 * kSweep)));
            const Vec2 first = Sub(start, center);
            paint.Draw(Pen::Thin, Arc(center, radius, std::atan2(first.v, first.u), kSweep));
        }
    }
}

} // namespace

bool AreOnCircle(const std::vector<Vec2>& points, double tolerance) {
    if (points.size() < 3) {
        return false;
    }
    const auto circle = Through(points[0], points[1], points[2]);
    const Vec2 along = Unit(Sub(points[1], points[0]));
    return std::all_of(points.begin(), points.end(), [&](const Vec2& p) {
        return circle ? std::abs(Distance(p, circle->center) - circle->radius) <= tolerance : std::abs(Cross(along, Sub(p, points[0]))) <= tolerance;
    });
}

std::vector<HoleCircle> HoleCirclesOf(const std::vector<CenterMark>& marks) {
    constexpr double kNear = 1.0e-3;
    constexpr std::size_t kMost = 200; // A plate with more has them in rows.
    std::vector<HoleCircle> out;
    std::map<std::pair<long long, bool>, std::vector<CenterMark>> bySize;
    for (const auto& mark : marks) {
        bySize[{std::llround(mark.radius / kNear), mark.hidden}].push_back(mark);
    }
    for (const auto& [size, holes] : bySize) {
        if (holes.size() < 3 || holes.size() > kMost) {
            continue;
        }
        Vec2 middle{};
        for (const auto& hole : holes) {
            middle = Add(middle, Mul(hole.at, 1.0 / static_cast<double>(holes.size())));
        }
        std::vector<Vec2> centers{middle};
        for (const auto& mark : marks) {
            centers.push_back(mark.at);
        }
        for (const auto& center : centers) {
            std::map<long long, std::vector<CenterMark>> byDistance;
            for (const auto& hole : holes) {
                if (const double away = Distance(hole.at, center); away > kNear) {
                    byDistance[std::llround(away / (2.0 * kNear))].push_back(hole);
                }
            }
            for (const auto& [away, ring] : byDistance) {
                std::vector<double> angles;
                for (const auto& hole : ring) {
                    angles.push_back(std::atan2(hole.at.v - center.v, hole.at.u - center.u));
                }
                std::sort(angles.begin(), angles.end());
                const double step = 2.0 * kPi / static_cast<double>(ring.size());
                bool isEven = ring.size() >= 3;
                for (std::size_t i = 0; i + 1 < angles.size() && isEven; ++i) {
                    isEven = std::abs(angles[i + 1] - angles[i] - step) < 1.0e-3;
                }
                const double radius = Distance(ring.front().at, center);
                if (isEven && std::none_of(out.begin(), out.end(), [&](const HoleCircle& other) { return Distance(other.at, center) < 0.01 && std::abs(other.radius - radius) < 0.01; })) {
                    out.push_back({center, radius, ring});
                }
            }
        }
    }
    return out;
}

void DrawCenters(const View& view, const ViewGeometry& geometry, SheetGraphics& out) {
    if (!view.centerMarks || view.pictorial) {
        return;
    }
    Painter paint(out, view.id);
    const auto& options = view.centers;
    const auto isWanted = [&](double radius) { return radius >= options.smallest - 1.0e-6 && (options.largest <= 0.0 || radius <= options.largest + 1.0e-6); };
    std::vector<CenterMark> marks;
    const auto take = [&](const std::vector<CenterMark>& from) {
        for (const auto& mark : from) {
            if ((!mark.hidden || view.hiddenLines) && isWanted(mark.radius) && !IsLeftOut(view, mark.at)) {
                marks.push_back(mark);
            }
        }
    };
    if (options.marks || options.patterns) {
        take(geometry.marks);
    }
    if (options.patterns) {
        for (const auto& circle : HoleCirclesOf(marks)) {
            std::vector<std::pair<Vec2, double>> holes;
            for (const auto& hole : circle.holes) {
                holes.emplace_back(ToSheet(view, hole.at), hole.radius * view.scale);
                std::erase_if(marks, [&](const CenterMark& mark) { return mark.at.u == hole.at.u && mark.at.v == hole.at.v; });
            }
            DrawHoleCircle(paint, ToSheet(view, circle.at), circle.radius * view.scale, holes);
        }
    }
    if (!options.marks) {
        marks.clear();
    }
    if (options.arcs) {
        take(geometry.arcMarks);
    }
    for (const auto& mark : marks) {
        DrawCross(paint, ToSheet(view, mark.at), mark.radius * view.scale + kPast);
    }
    for (const auto& line : geometry.centerLines) {
        if (options.lines && (!line.hidden || view.hiddenLines) && (line.radius == 0.0 || isWanted(line.radius)) &&
            !WithoutBreaks(view, Line(line.from, line.to)).empty()) {
            DrawPast(paint, ToSheet(view, line.from), ToSheet(view, line.to));
        }
    }
}

void DrawCenter(const View& view, const ViewGeometry& geometry, const CenterItem& item, SheetGraphics& out) {
    Painter paint(out, item.id);
    std::vector<AnchorPlace> places;
    for (const auto& anchor : item.anchors) {
        auto place = Locate(geometry, anchor);
        if (!place) {
            if (out.lost.empty() || out.lost.back() != item.id) {
                out.lost.push_back(item.id);
            }
            place = AnchorPlace{AnchorPlace::Kind::Point, anchor.last, anchor.last};
        }
        place->from = ToSheet(view, place->from);
        place->to = ToSheet(view, place->to);
        place->radius *= view.scale;
        places.push_back(*place);
    }
    switch (item.kind) {
    case CenterKind::Mark: {
        const auto* edge = geometry.Find(item.anchors[0].body, item.anchors[0].edge);
        DrawCross(paint, places[0].from, (edge ? edge->radius * view.scale : 0.0) + kPast);
        break;
    }
    case CenterKind::Line:
        if (places[0].kind == AnchorPlace::Kind::Line && places[1].kind == AnchorPlace::Kind::Line) {
            DrawMidway(paint, places[0], places[1]);
        } else {
            const auto middle = [](const AnchorPlace& place) { return drawing::detail::Middle(place.from, place.to); };
            DrawPast(paint, middle(places[0]), middle(places[1]));
        }
        break;
    case CenterKind::Pattern: {
        const auto circle = Through(places[0].from, places[1].from, places[2].from);
        if (!circle) { // Holes in a row
            for (std::size_t i = 0; i + 1 < places.size(); ++i) {
                paint.Line(Pen::Center, places[i].from, places[i + 1].from);
            }
            break;
        }
        std::vector<std::pair<Vec2, double>> holes;
        for (std::size_t i = 0; i < places.size(); ++i) {
            const auto* edge = geometry.Find(item.anchors[i].body, item.anchors[i].edge);
            holes.emplace_back(places[i].from, edge ? edge->radius * view.scale : 0.0);
        }
        DrawHoleCircle(paint, circle->center, circle->radius, holes);
        break;
    }
    }
}

std::vector<Curve> CurvesOf(SketchKind kind, const std::vector<Vec2>& points) {
    switch (kind) {
    case SketchKind::Line: {
        Curve line;
        line.kind = points.size() == 2 ? Curve::Kind::Line : Curve::Kind::Polyline;
        line.points = points;
        return {line};
    }
    case SketchKind::Rectangle: {
        const Vec2 right{points[1].u, points[0].v};
        const Vec2 up{points[0].u, points[1].v};
        return {Line(points[0], right), Line(right, points[1]), Line(points[1], up), Line(up, points[0])};
    }
    case SketchKind::Circle:
        return {Arc(points[0], std::max(Distance(points[0], points[1]), 0.01), 0.0, 2.0 * kPi)};
    case SketchKind::Arc: {
        const auto circle = Through(points[0], points[1], points[2]);
        if (!circle) {
            return {Line(points[0], points[2])};
        }
        const bool isLeftTurn = Cross(Sub(points[1], points[0]), Sub(points[2], points[1])) > 0.0;
        const Vec2 first = Sub(isLeftTurn ? points[0] : points[2], circle->center);
        const Vec2 last = Sub(isLeftTurn ? points[2] : points[0], circle->center);
        const double start = std::atan2(first.v, first.u);
        double sweep = std::atan2(last.v, last.u) - start;
        sweep = sweep <= 0.0 ? sweep + 2.0 * kPi : sweep;
        return {Arc(circle->center, circle->radius, start, sweep)};
    }
    default:
        return {}; // A cloud or a mark is no geometry.
    }
}

void DrawSketch(const View* view, const SheetSketch& sketch, SheetGraphics& out) {
    Painter paint(out, sketch.id);
    std::vector<Vec2> points = sketch.points;
    if (view) {
        for (auto& p : points) {
            p = ToSheet(*view, p);
        }
    }
    const Pen pen = sketch.style == SketchStyle::Thick    ? Pen::Frame
                    : sketch.style == SketchStyle::Dashed ? Pen::Hidden
                    : sketch.style == SketchStyle::Center ? Pen::Center
                                                          : Pen::Thin;
    for (auto& curve : CurvesOf(sketch.kind, points)) {
        paint.Draw(pen, std::move(curve));
    }
    switch (sketch.kind) {
    case SketchKind::Cloud:
        DrawCloud(paint, points[0], points[1]);
        if (!sketch.text.empty()) {
            DrawTag(paint, {std::max(points[0].u, points[1].u) + 8.0, std::max(points[0].v, points[1].v) + 4.0}, sketch.text);
        }
        break;
    case SketchKind::Tag:
        DrawTag(paint, points[0], sketch.text);
        break;
    default:
        break;
    }
}

void DrawBendNotes(const View& view, const ViewGeometry& geometry, const DocumentInfo& info, bool numbers, SheetGraphics& out) {
    constexpr double kText = 2.8;
    Painter paint(out, view.id);
    for (std::size_t i = 0; i < geometry.bends.size(); ++i) {
        const auto& bend = geometry.bends[i];
        if (bend.lines.empty()) {
            continue;
        }
        const auto longest = *std::max_element(bend.lines.begin(), bend.lines.end(), [](const auto& a, const auto& b) {
            return Distance(a.first, a.second) < Distance(b.first, b.second);
        });
        const Vec2 middle = Middle(longest.first, longest.second);
        if (IsLeftOut(view, middle)) {
            continue;
        }
        const std::string text = numbers ? "B" + std::to_string(i + 1)
                                         : std::string(bend.up ? "UP " : "DOWN ") + NumberText(bend.angle, 1) + "° R" + LengthNumber(bend.radius, info.unit, 2, info.standard);
        const Vec2 way = Sub(longest.second, longest.first);
        const double angle = Readable(std::atan2(way.v, way.u));
        const Vec2 up{-std::sin(angle), std::cos(angle)};
        paint.Text(text, Add(ToSheet(view, middle), Mul(up, 0.8)), kText, Align::Center, angle);
    }
}

} // namespace spark3d::drawing
