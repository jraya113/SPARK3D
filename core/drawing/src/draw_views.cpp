// How a view is drawn on the sheet: its lines, hatches, breaks, threads and label.
#include "spark3d/drawing/sheet_graphics.hpp"

#include "painter.hpp"
#include "sheet_parts.hpp"
#include "vec.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <tuple>
#include <utility>

namespace spark3d::drawing {

using namespace detail;

namespace {

constexpr double kHatchSpacing = 3.0;

Curve OnSheet(const View& view, const Curve& curve) {
    Curve out = curve;
    for (auto& p : out.points) {
        p = ToSheet(view, p);
    }
    out.center = ToSheet(view, curve.center);
    out.radius *= view.scale;
    return out;
}

/// A thin line with a zigzag at each end of what a view leaves out.
void DrawBreakLines(Painter& paint, const View& view, const ViewGeometry& geometry) {
    constexpr double kPast = 3.0;
    const Vec2 low = ToSheet(view, geometry.low);
    const Vec2 high = ToSheet(view, geometry.high);
    for (const bool upright : {true, false}) {
        const double start = (upright ? low.v : low.u) - kPast;
        const double end = (upright ? high.v : high.u) + kPast;
        const double middle = 0.5 * (start + end);
        for (const auto& part : BreaksOf(view, upright)) {
            for (const double edge : {part.from, part.to}) {
                const Vec2 place = ToSheet(view, {edge, edge});
                Curve zigzag;
                zigzag.kind = Curve::Kind::Polyline;
                for (const auto& [along, aside] : {std::pair{start, 0.0}, std::pair{middle - 1.8, 0.0}, std::pair{middle - 0.9, -1.3},
                                                   std::pair{middle + 0.9, 1.3}, std::pair{middle + 1.8, 0.0}, std::pair{end, 0.0}}) {
                    zigzag.points.push_back(upright ? Vec2{place.u + aside, along} : Vec2{along, place.v + aside});
                }
                paint.Draw(Pen::Thin, std::move(zigzag));
            }
        }
    }
}

/// The line around what a detail view shows, in that view or in its parent.
void DrawFence(Painter& paint, const View& on, const View& detail) {
    const Region region = DetailRegion(detail);
    if (region.round) {
        paint.Draw(Pen::Thin, Arc(ToSheet(on, region.from), Distance(region.from, region.to) * on.scale, 0.0, 2.0 * kPi));
    } else {
        paint.Box(Pen::Thin, ToSheet(on, region.Low()), ToSheet(on, region.High()));
    }
}

/// ASME Y14.6 draws the other diameter of a thread with dashes, all around. ISO 6410 has a thin line for it, and
/// leaves about a quarter of the circle open.
void DrawThreads(Painter& paint, const View& view, const ViewGeometry& geometry, DimensionStandard standard) {
    for (const auto& line : geometry.threadLines) {
        if (line.hidden && !view.hiddenLines) {
            continue;
        }
        Curve curve = line.curve;
        const bool isIso = standard == DimensionStandard::Iso;
        if (isIso && line.kind == ThreadLine::Kind::Round && curve.sweep > 2.0 * kPi - 1.0e-6) {
            curve = Arc(curve.center, curve.radius, 95.0 / 180.0 * kPi, 265.0 / 180.0 * kPi);
        }
        const Pen pen = line.hidden                              ? Pen::Hidden
                        : line.kind == ThreadLine::Kind::End ? Pen::Outline
                        : isIso                              ? Pen::Thin
                                                             : Pen::Hidden;
        for (const auto& piece : WithoutBreaks(view, curve)) {
            paint.Draw(pen, OnSheet(view, piece));
        }
    }
}

} // namespace

void DrawView(const Sheet& sheet, const View& view, const ViewGeometry& geometry, DimensionStandard standard, SheetGraphics& out) {
    Painter paint(out, view.id);
    if (!geometry.error.empty()) {
        out.errors.push_back(geometry.error);
        paint.Text(geometry.error, view.at, kTextHeight, Align::Center);
        return;
    }
    if (!geometry.overlayError.empty()) {
        out.errors.push_back(geometry.overlayError);
    }
    if (geometry.pending) {
        out.pending = true;
        const Vec2 low = ToSheet(view, geometry.low);
        const Vec2 high = ToSheet(view, geometry.high);
        const Vec2 corners[] = {low, {high.u, low.v}, high, {low.u, high.v}};
        for (std::size_t i = 0; i < 4; ++i) {
            paint.Line(Pen::Hidden, corners[i], corners[(i + 1) % 4]);
        }
        paint.Text("Drawing this view...", {0.5 * (low.u + high.u), 0.5 * (low.v + high.v)}, kTextHeight, Align::Center);
        return;
    }
    for (const auto& face : geometry.cuts) {
        for (const auto& [from, to] : Hatch(geometry, face, kHatchSpacing / view.scale)) {
            for (const auto& piece : WithoutBreaks(view, Line(from, to))) {
                paint.Draw(Pen::Thin, OnSheet(view, piece));
            }
        }
    }
    // The strongest lines come last, so that they cover the others.
    for (const auto line : {LineClass::Trail, LineClass::BreakOut, LineClass::Hidden, LineClass::Bend, LineClass::Tangent, LineClass::Above, LineClass::Behind, LineClass::Axis,
                            LineClass::Fine, LineClass::Visible, LineClass::Overlay}) {
        if ((line == LineClass::Hidden && !view.hiddenLines) || (line == LineClass::Tangent && !view.tangentEdges)) {
            continue;
        }
        for (const auto& drawn : geometry.curves) {
            if (drawn.line == line) {
                const Pen pen = line == LineClass::Hidden || line == LineClass::Above ? Pen::Hidden
                                : line == LineClass::Bend || line == LineClass::Axis ? Pen::Center
                                : line == LineClass::Tangent ? Pen::Tangent
                                : line == LineClass::Overlay ? Pen::Phantom
                                : line == LineClass::Trail || line == LineClass::BreakOut || line == LineClass::Behind || line == LineClass::Fine ? Pen::Thin
                                                             : Pen::Outline;
                for (const auto& piece : WithoutBreaks(view, drawn.curve)) {
                    paint.Draw(pen, OnSheet(view, piece));
                }
            }
        }
    }
    if (view.threads) {
        DrawThreads(paint, view, geometry, standard);
    }
    DrawCenters(view, geometry, out);
    DrawBreakLines(paint, view, geometry);
    DrawLabels(view, geometry, out);
    if (view.kind == ViewKind::Detail) {
        DrawFence(paint, view, view);
    }

    if (view.crop && view.kind != ViewKind::Detail) {
        const Vec2 low = ToSheet(view, view.crop->Low());
        const Vec2 high = ToSheet(view, view.crop->High());
        const std::array corners{low, Vec2{high.u, low.v}, high, Vec2{low.u, high.v}};
        for (std::size_t i = 0; i < corners.size(); ++i) {
            paint.Line(Pen::Thin, corners[i], corners[(i + 1) % corners.size()]);
        }
    }

    const bool otherScale = std::abs(view.scale - MainScale(sheet)) > 1.0e-9;
    std::string label;
    if (view.showLabel) {
        label = !view.flat.empty() && view.name.empty() ? "FLAT PATTERN" : view.kind == ViewKind::Section ? view.name + "-" + view.name
                                                                                     : view.name;
    }
    if (otherScale) {
        label += (label.empty() ? "" : " ") + ("(" + ScaleText(view.scale) + ")");
    }
    const Vec2 top = ToSheet(view, {geometry.Center().u, geometry.high.v});
    paint.Text(label, {top.u, top.v + 6.0}, view.showLabel ? 5.0 : kTextHeight, Align::Center);
}

/// Shows in the parent view where a section or detail view comes from.
void DrawOrigin(const Drawing& drawing, const View& parent, const View& view, SheetGraphics& out) {
    Painter paint(out, view.id);
    if (view.kind == ViewKind::Detail) {
        DrawFence(paint, parent, view);
        const Vec2 beside = view.detailHalf ? Add(ToSheet(parent, DetailRegion(view).High()), {1.5, 1.5})
                                            : Polar(ToSheet(parent, view.detailCenter), view.detailRadius * parent.scale + 1.5, kPi / 4.0);
        paint.Text(view.name, beside, 5.0);
        return;
    }
    if (view.kind != ViewKind::Section) {
        return;
    }
    std::vector<Vec2> line = CutLineOf(view);
    for (auto& p : line) {
        p = ToSheet(parent, p);
    }
    // The arrows show which way the viewer looks.
    const Vec2 look = Mul(view.direction, drawing.projection == Projection::ThirdAngle ? -1.0 : 1.0);
    constexpr double kEnd = 6.0;
    constexpr double kArrowLine = 8.0;
    for (std::size_t i = 0; i + 1 < line.size(); ++i) {
        const Vec2& from = line[i];
        const Vec2& to = line[i + 1];
        const Vec2 along = Unit(Sub(to, from));
        paint.Line(Pen::Center, from, to);
        // Its ends and bends are thick.
        for (const auto& [end, inward, isEnd] : {std::tuple{from, along, i == 0}, std::tuple{to, Mul(along, -1.0), i + 2 == line.size()}}) {
            paint.Line(Pen::Cut, end, Add(end, Mul(inward, std::min(isEnd ? kEnd : 0.5 * kEnd, 0.4 * Distance(from, to)))));
            if (!isEnd) {
                continue;
            }
            // The open end of a half section has no arrow, because the line leads towards the viewer there.
            const bool isOpen = std::abs(Cross(along, look)) < 1.0e-6;
            // A stretch that is turned flat is looked at squarely.
            const Vec2 square = drawing::detail::Left(along);
            const Vec2 way = isOpen || !IsUnfolded(view) ? look : Mul(square, Dot(square, look) < 0.0 ? -1.0 : 1.0);
            const Vec2 tail = isOpen ? end : Sub(end, Mul(way, kArrowLine));
            if (!isOpen) {
                paint.Line(Pen::Thin, tail, end);
                paint.Arrow(end, way, 4.0);
            }
            const Vec2 letter = Add(tail, isOpen ? Mul(inward, -3.0) : Mul(way, -3.0));
            paint.Text(view.name, {letter.u, letter.v - 2.5}, 5.0, Align::Center);
        }
    }
}

} // namespace spark3d::drawing
