// Gaps in the lines of dimensions, where they cross other lines or texts.
#include "spark3d/drawing/sheet_graphics.hpp"

#include "sheet_parts.hpp"
#include "vec.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace spark3d::drawing {

using namespace detail;

/// Makes gaps where the extension lines of dimensions that want it cross the lines of others.
void ClearCrossings(const Sheet& sheet, std::vector<Stroke>& strokes) {
    constexpr double kAround = 1.2;
    const auto dimensionOf = [&](const Stroke& stroke) { return stroke.owner == 0 ? nullptr : FindDimension(sheet, stroke.owner); };
    std::vector<Stroke> out;
    for (const auto& stroke : strokes) {
        const auto* own = stroke.extension ? dimensionOf(stroke) : nullptr;
        if (!own || !own->clear) {
            out.push_back(stroke);
            continue;
        }
        const Vec2 from = stroke.curve.points.front();
        const Vec2 way = Sub(stroke.curve.points.back(), from);
        const double length = Length(way);
        std::vector<double> crossings;
        for (const auto& other : strokes) {
            if (other.owner == stroke.owner || other.extension || other.curve.kind != Curve::Kind::Line || !dimensionOf(other)) {
                continue;
            }
            const Vec2 start = other.curve.points.front();
            const Vec2 along = Sub(other.curve.points.back(), start);
            const double turn = Cross(way, along);
            if (std::abs(turn) < 1.0e-9) {
                continue;
            }
            const double here = Cross(Sub(start, from), along) / turn;
            const double there = Cross(Sub(start, from), way) / turn;
            if (here > 0.0 && here < 1.0 && there > 0.0 && there < 1.0) {
                crossings.push_back(here * length);
            }
        }
        std::sort(crossings.begin(), crossings.end());
        double done = 0.0;
        const auto keep = [&](double to) {
            if (to - done > 0.2) {
                out.push_back({stroke.owner, stroke.pen, Line(Add(from, Mul(way, done / length)), Add(from, Mul(way, to / length))), true});
            }
        };
        for (const double at : crossings) {
            keep(at - kAround);
            done = std::max(done, at + kAround);
        }
        keep(length);
    }
    strokes = std::move(out);
}

void ClearTexts(const Sheet& sheet, SheetGraphics& out) {
    constexpr double kAround = 0.8;
    struct Box {
        int owner;
        Vec2 middle;
        Vec2 along;
        Vec2 half;
    };
    std::vector<Box> boxes;
    for (const auto& label : out.labels) {
        if (label.owner == 0 || !FindDimension(sheet, label.owner)) {
            continue;
        }
        const double width = TextWidth(label.text, label.height, label.bold);
        const Vec2 along{std::cos(label.angle), std::sin(label.angle)};
        const double start = label.align == Align::Left ? 0.5 * width : label.align == Align::Center ? 0.0 : -0.5 * width;
        boxes.push_back({label.owner, Add(label.at, Add(Mul(along, start), Mul(Left(along), 0.5 * label.height))), along,
                         {0.5 * width + kAround, 0.5 * label.height + kAround}});
    }
    if (boxes.empty()) {
        return;
    }
    std::vector<Stroke> kept;
    for (auto& stroke : out.strokes) {
        if (stroke.owner == 0 || stroke.curve.kind != Curve::Kind::Line || !FindDimension(sheet, stroke.owner)) {
            kept.push_back(std::move(stroke));
            continue;
        }
        const Vec2 from = stroke.curve.points.front();
        const Vec2 to = stroke.curve.points.back();
        std::vector<std::pair<double, double>> gaps; // From 0 to 1 along the line
        for (const auto& box : boxes) {
            if (box.owner == stroke.owner) {
                continue;
            }
            const auto local = [&](const Vec2& p) { return Vec2{Dot(Sub(p, box.middle), box.along), Dot(Sub(p, box.middle), Left(box.along))}; };
            const auto [first, last] = Region{false, Mul(box.half, -1.0), box.half}.Inside(local(from), local(to));
            if (first < last) {
                gaps.emplace_back(first, last);
            }
        }
        if (gaps.empty()) {
            kept.push_back(std::move(stroke));
            continue;
        }
        std::sort(gaps.begin(), gaps.end());
        const double length = Distance(from, to);
        double done = 0.0;
        const auto keep = [&](double end) {
            if ((end - done) * length > 0.2) {
                Stroke piece = stroke;
                piece.curve = Line(Add(from, Mul(Sub(to, from), done)), Add(from, Mul(Sub(to, from), end)));
                kept.push_back(std::move(piece));
            }
        };
        for (const auto& [first, last] : gaps) {
            keep(first);
            done = std::max(done, last);
        }
        keep(1.0);
    }
    out.strokes = std::move(kept);
}

} // namespace spark3d::drawing
