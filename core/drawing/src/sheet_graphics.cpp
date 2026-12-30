#include "spark3d/drawing/sheet_graphics.hpp"

#include "spark3d/drawing/arrange.hpp"
#include "spark3d/drawing/dimensions.hpp"
#include "spark3d/drawing/feature_notes.hpp"
#include "glyphs.hpp"
#include "painter.hpp"
#include "vec.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <tuple>

namespace spark3d::drawing {

using namespace detail;

namespace {

constexpr double kTextLift = 1.0;  // Between a dimension line and its text
constexpr double kHatchSpacing = 3.0;

/// Widths of the printable ASCII characters in Helvetica, in 1/1000 of the font size.
constexpr std::array<int, 95> kWidths{
    278, 278, 355, 556, 556, 889, 667, 191, 333, 333, 389, 584, 278, 333, 278, 278, 556, 556, 556,
    556, 556, 556, 556, 556, 556, 556, 278, 278, 584, 584, 584, 556, 1015, 667, 667, 722, 722, 667,
    611, 778, 722, 278, 500, 667, 556, 833, 722, 778, 667, 778, 722, 667, 611, 722, 667, 944, 667,
    667, 611, 278, 278, 278, 469, 556, 333, 556, 556, 500, 556, 556, 278, 556, 556, 222, 222, 500,
    222, 833, 556, 556, 556, 556, 333, 500, 278, 556, 500, 722, 500, 500, 500, 334, 260, 334, 584};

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

bool IsAsme(const Dimension& dimension) { return dimension.standard == DimensionStandard::Asme; }

/// Whether the text stands level in a gap of its line, as ASME wants it, instead of above the line.
bool IsInLine(const Dimension& dimension) {
    return dimension.look.place == TextPlace::Standard ? IsAsme(dimension) : dimension.look.place == TextPlace::InLine;
}

/// The pieces of a text, with the signs that were typed in its prefix and suffix.
DimensionTexts SignedTexts(const Dimension& dimension, double value) {
    Dimension shown = dimension;
    if (IsAsme(dimension)) {
        shown.prefix = WithSigns(dimension.prefix);
        shown.suffix = WithSigns(dimension.suffix);
    }
    return TextsOf(shown, value);
}

constexpr double kBetweenLimits = 1.2; // Height of the gap between two values above each other

/// ASME: writes the text with its middle at `center`. All of it has the same height, and it is level
/// unless `angle` says otherwise.
void DrawLevelText(Painter& paint, const Dimension& dimension, double value, const Vec2& center, double angle = 0.0) {
    const auto texts = SignedTexts(dimension, value);
    const Vec2 half = HalfOfText(dimension, value);
    const Vec2 along{std::cos(angle), std::sin(angle)};
    const auto at = [&](double u, double v) { return Add(center, Add(Mul(along, u), Mul(drawing::detail::Left(along), v))); };
    if (dimension.basic) {
        const std::array corners{at(-half.u, -half.v), at(half.u, -half.v), at(half.u, half.v), at(-half.u, half.v)};
        for (std::size_t i = 0; i < corners.size(); ++i) {
            paint.Line(Pen::Thin, corners[i], corners[(i + 1) % corners.size()]);
        }
    }
    double u = (dimension.basic ? 1.0 : 0.0) - half.u;
    const double base = -0.5 * dimension.look.height;
    paint.Text(texts.before, at(u, base), dimension.look.height, Align::Left, angle);
    u += TextWidth(texts.before, dimension.look.height);
    if (!texts.upper.empty()) {
        const double apart = 0.5 * (dimension.look.height + kBetweenLimits);
        paint.Text(texts.upper, at(u, base + apart), dimension.look.height, Align::Left, angle);
        paint.Text(texts.lower, at(u, base - apart), dimension.look.height, Align::Left, angle);
        u += std::max(TextWidth(texts.upper, dimension.look.height), TextWidth(texts.lower, dimension.look.height));
    }
    paint.Text(texts.after, at(u, base), dimension.look.height, Align::Left, angle);
}

/// How far a line along `way` through the middle of a level text has to stop before that middle.
double GapFor(const Vec2& half, const Vec2& way) {
    constexpr double kClear = 1.0;
    const double toSide = std::abs(way.u) > 1.0e-9 ? half.u / std::abs(way.u) : 1.0e9;
    const double toTop = std::abs(way.v) > 1.0e-9 ? half.v / std::abs(way.v) : 1.0e9;
    return std::min(toSide, toTop) + kClear;
}

/// Where the parts of a broken dimension line are, measured along it from its first end.
struct BrokenLine {
    double text = 0.0;       // Middle of the text
    bool arrowsInside = true; // They point outward, from between the ends
    std::vector<std::pair<double, double>> lines;
};

/// ASME: the line stops at both sides of its text. Without enough room the arrows go outside, and
/// then the text too.
BrokenLine Break(double length, double text, double gap, double arrow) {
    constexpr double kStub = 1.0; // Of line behind an arrow
    const double tail = 2.0 * arrow;
    BrokenLine out;
    out.text = text;
    if (text > 0.0 && text < length) {
        if (std::min(text, length - text) >= gap + arrow + kStub) {
            out.lines = {{0.0, text - gap}, {text + gap, length}};
            return out;
        }
        if (2.0 * gap <= length) { // Between the ends, as near to where it was put as it fits
            out.text = std::clamp(text, gap, length - gap);
            if (length >= 2.0 * (gap + arrow + kStub)) {
                out.text = std::clamp(text, gap + arrow + kStub, length - gap - arrow - kStub);
                out.lines = {{0.0, out.text - gap}, {out.text + gap, length}};
                return out;
            }
            out.arrowsInside = false;
            out.lines = {{-tail, 0.0}, {length, length + tail}};
            return out;
        }
    }
    out.arrowsInside = length >= tail + kStub;
    const double least = gap + (out.arrowsInside ? kStub : arrow + kStub);
    double start = out.arrowsInside ? 0.0 : -tail;
    double end = out.arrowsInside ? length : length + tail;
    if (text >= 0.5 * length) {
        out.text = std::max(text, length + least);
        end = out.text - gap;
    } else {
        out.text = std::min(text, -least);
        start = out.text + gap;
    }
    if (out.arrowsInside) {
        out.lines = {{start, end}};
    } else {
        out.lines = {{start, 0.0}, {length, end}};
    }
    return out;
}

/// Writes the text of a dimension with the middle of its base line at `at`. ISO: a tolerance with
/// two values has them above each other in smaller letters.
void DrawDimensionText(Painter& paint, const Dimension& dimension, double value, const Vec2& at, double angle) {
    const Vec2 along{std::cos(angle), std::sin(angle)};
    const Vec2 up = drawing::detail::Left(along);
    const auto texts = SignedTexts(dimension, value);
    if (dimension.basic) {
        const double half = 0.5 * TextWidth(DimensionText(dimension, value), dimension.look.height) + 1.0;
        const auto corner = [&](double u, double v) { return Add(at, Add(Mul(along, u), Mul(up, v))); };
        const std::array corners{corner(-half, -0.7), corner(half, -0.7), corner(half, dimension.look.height + 0.9), corner(-half, dimension.look.height + 0.9)};
        for (std::size_t i = 0; i < corners.size(); ++i) {
            paint.Line(Pen::Thin, corners[i], corners[(i + 1) % corners.size()]);
        }
    }
    if (texts.upper.empty()) {
        paint.Text(texts.before + texts.after, at, dimension.look.height, Align::Center, angle);
        return;
    }
    const double small = dimension.look.height * (dimension.tolerance == ToleranceKind::Limits ? 0.8 : 2.5 / 3.5);
    const double mainWidth = TextWidth(texts.before, dimension.look.height);
    const double stack = std::max(TextWidth(texts.upper, small), TextWidth(texts.lower, small));
    const Vec2 left = Sub(at, Mul(along, 0.5 * (mainWidth + stack)));
    paint.Text(texts.before, left, dimension.look.height, Align::Left, angle);
    const Vec2 column = Add(left, Mul(along, mainWidth));
    paint.Text(texts.lower, column, small, Align::Left, angle);
    paint.Text(texts.upper, Add(column, Mul(up, small + 0.8)), small, Align::Left, angle);
}

double DimensionTextWidth(const Dimension& dimension, double value) {
    return TextWidth(DimensionText(dimension, value), dimension.look.height);
}

/// The end of a line that a dimension line at `text` is nearest to.
Vec2 NearEnd(const AnchorPlace& place, const Vec2& text) {
    return place.kind == AnchorPlace::Kind::Line && Distance(place.to, text) < Distance(place.from, text) ? place.to
                                                                                                          : place.from;
}

void DrawLinear(Painter& paint, const Dimension& dimension, double value, AnchorPlace a, AnchorPlace b, const Vec2& text) {
    Vec2 along{1.0, 0.0};
    const bool lineA = a.kind == AnchorPlace::Kind::Line;
    const bool lineB = b.kind == AnchorPlace::Kind::Line;
    if (dimension.kind == DimensionKind::Vertical) {
        along = {0.0, 1.0};
    } else if (dimension.kind == DimensionKind::Aligned) {
        if (lineA || lineB) {
            const auto& line = lineA ? a : b;
            along = drawing::detail::Left(Unit(Sub(line.to, line.from)));
        } else {
            along = Unit(Sub(b.from, a.from));
        }
    }
    Vec2 from = NearEnd(a, text);
    Vec2 to = NearEnd(b, text);
    if (Dot(Sub(to, from), along) < 0.0) {
        std::swap(from, to);
    }
    const Vec2 across = drawing::detail::Left(along);
    const double level = Dot(text, across);
    const auto onLine = [&](const Vec2& p) { return Add(p, Mul(across, level - Dot(p, across))); };
    const Vec2 low = onLine(from);
    const Vec2 high = onLine(to);
    for (const auto& [part, end] : {std::pair{from, low}, std::pair{to, high}}) {
        const double length = Distance(part, end);
        if (length > dimension.look.gap) {
            const Vec2 way = Unit(Sub(end, part));
            paint.Extension(Add(part, Mul(way, dimension.look.gap)), Add(end, Mul(way, dimension.look.overshoot)));
        }
    }
    const double length = Distance(low, high);
    if (IsInLine(dimension)) {
        const auto line = Break(length, Dot(Sub(text, low), along), GapFor(HalfOfText(dimension, value), along), dimension.look.arrow);
        const auto at = [&](double reach) { return Add(low, Mul(along, reach)); };
        for (const auto& [start, end] : line.lines) {
            paint.Line(Pen::Thin, at(start), at(end));
        }
        paint.Arrow(low, Mul(along, line.arrowsInside ? -1.0 : 1.0));
        paint.Arrow(high, Mul(along, line.arrowsInside ? 1.0 : -1.0));
        DrawLevelText(paint, dimension, value, at(line.text));
        return;
    }
    const double width = DimensionTextWidth(dimension, value);
    const double place = Dot(Sub(text, low), along); // Of the text along the line
    const bool inside = place > 0.0 && place < length;
    const bool roomForArrows = length >= 2.0 * dimension.look.arrow + (inside ? std::min(width, 4.0) : 1.0);
    double start = 0.0;
    double end = length;
    if (roomForArrows) {
        paint.Arrow(low, Mul(along, -1.0));
        paint.Arrow(high, along);
    } else {
        paint.Arrow(low, along);
        paint.Arrow(high, Mul(along, -1.0));
        start = -2.0 * dimension.look.arrow;
        end = length + 2.0 * dimension.look.arrow;
    }
    if (!inside) { // The line goes on below the text.
        start = std::min(start, place - 0.5 * width);
        end = std::max(end, place + 0.5 * width);
    }
    paint.Line(Pen::Thin, Add(low, Mul(along, start)), Add(low, Mul(along, end)));
    const double angle = Readable(std::atan2(along.v, along.u));
    const Vec2 up{-std::sin(angle), std::cos(angle)};
    DrawDimensionText(paint, dimension, value, Add(Add(low, Mul(along, place)), Mul(up, kTextLift)), angle);
}

/// The direction on the arc that is nearest to `way`, seen from its center.
Vec2 NearestOnArc(const AnchorPlace& arc, const Vec2& way) {
    if (arc.sweep <= 0.0 || arc.sweep >= 2.0 * kPi - 1.0e-6) {
        return way;
    }
    const double middle = arc.start + 0.5 * arc.sweep;
    const double off = std::remainder(std::atan2(way.v, way.u) - middle, 2.0 * kPi);
    return std::abs(off) <= 0.5 * arc.sweep + 1.0e-6 ? way : Polar({}, 1.0, middle + std::copysign(0.5 * arc.sweep, off));
}

bool IsOnArc(const AnchorPlace& arc, const Vec2& way) {
    return Distance(NearestOnArc(arc, way), way) < 1.0e-9;
}

/// The text is not in front of the arc. The leader goes from it through the center to the arc, or to the nearer end.
void DrawRoundLeader(Painter& paint, const Dimension& dimension, double value, const AnchorPlace& arc, const Vec2& way, const Vec2& text) {
    constexpr double kShoulder = 3.0;
    const bool isLevel = IsInLine(dimension);
    const double half = isLevel ? HalfOfText(dimension, value).u : 0.5 * DimensionTextWidth(dimension, value);
    const Vec2 back = Mul(way, -1.0);
    const bool isBehind = IsOnArc(arc, back);
    const Vec2 toward = isBehind ? back : NearestOnArc(arc, way);
    const double side = Add(arc.from, Mul(toward, arc.radius)).u >= text.u ? 1.0 : -1.0; // Where the shoulder is, seen from the text
    const Vec2 end{text.u + side * (half + 1.0), text.v};
    const Vec2 bend{end.u + (isLevel ? side * kShoulder : 0.0), text.v};
    const bool isNear = Distance(bend, arc.from) < 1.0;
    const Vec2 tip = Add(arc.from, Mul(isBehind && !isNear ? NearestOnArc(arc, Unit(Sub(arc.from, bend))) : toward, arc.radius));
    paint.Arrow(tip, Distance(bend, tip) > 1.0e-6 ? Unit(Sub(tip, bend)) : toward);
    paint.Line(Pen::Thin, tip, bend);
    if (isLevel) {
        paint.Line(Pen::Thin, bend, end);
        DrawLevelText(paint, dimension, value, text);
        return;
    }
    paint.Line(Pen::Thin, bend, {text.u - side * half, text.v});
    DrawDimensionText(paint, dimension, value, {text.u, text.v + kTextLift}, 0.0);
}

/// ASME: the text of a round size stands in its broken line inside the circle, or beside a level
/// shoulder outside.
void DrawRoundLevel(Painter& paint, const Dimension& dimension, double value, const AnchorPlace& arc, const Vec2& wanted) {
    constexpr double kShoulder = 3.0;
    const Vec2& center = arc.from;
    const double radius = arc.radius;
    const Vec2 way = Distance(center, wanted) > 1.0e-6 ? Unit(Sub(wanted, center)) : Vec2{1.0, 0.0};
    const Vec2 half = HalfOfText(dimension, value);
    const double gap = GapFor(half, way);
    const bool whole = dimension.kind == DimensionKind::Diameter && IsOnArc(arc, Mul(way, -1.0));
    const auto at = [&](double reach) { return Add(center, Mul(way, reach)); };
    const double most = radius - dimension.look.arrow - 1.0 - gap; // The text leaves room for the arrow.
    const double place = std::min(Distance(center, wanted), most);
    if (Distance(center, wanted) < radius && most > 0.0 && (!whole || place - gap >= dimension.look.arrow + 1.0 - radius)) {
        paint.Line(Pen::Thin, at(place + gap), at(radius));
        paint.Arrow(at(radius), way);
        if (whole) {
            paint.Line(Pen::Thin, at(-radius), at(place - gap));
            paint.Arrow(at(-radius), Mul(way, -1.0));
        } else if (dimension.jog) {
            // The line ends behind the text with a fold, because the center is too far away to show.
            const Vec2 fold = at(place - gap - 2.0);
            const Vec2 back = Add(fold, Add(Mul(way, -1.5), Mul(drawing::detail::Left(way), 5.0)));
            paint.Line(Pen::Thin, at(place - gap), fold);
            paint.Line(Pen::Thin, fold, back);
            paint.Line(Pen::Thin, back, Sub(back, Mul(way, 8.0)));
        } else if (place - gap > 0.0) {
            paint.Line(Pen::Thin, center, at(place - gap));
        }
        DrawLevelText(paint, dimension, value, at(place));
        return;
    }
    // Outside, the arrow points at the center.
    Vec2 text = wanted;
    const double side = way.u >= 0.0 ? -1.0 : 1.0; // Where the shoulder is, seen from the text
    if (Distance(center, wanted) < radius) {
        text = Add(at(radius + 6.0), {-side * (half.u + 1.0 + kShoulder), 0.0});
    }
    const Vec2 end{text.u + side * (half.u + 1.0), text.v};
    const Vec2 bend{end.u + side * kShoulder, text.v};
    const Vec2 leader = NearestOnArc(arc, Distance(bend, center) > radius ? Unit(Sub(bend, center)) : way);
    const Vec2 tip = Add(center, Mul(leader, radius));
    paint.Arrow(tip, Mul(leader, -1.0));
    paint.Line(Pen::Thin, tip, bend);
    paint.Line(Pen::Thin, bend, end);
    DrawLevelText(paint, dimension, value, text);
}

void DrawRound(Painter& paint, const Dimension& dimension, double value, const AnchorPlace& arc, const Vec2& text) {
    const Vec2& center = arc.from;
    const double radius = arc.radius;
    const Vec2 way = Distance(center, text) > 1.0e-6 ? Unit(Sub(text, center)) : Vec2{1.0, 0.0};
    if (!IsOnArc(arc, way)) {
        DrawRoundLeader(paint, dimension, value, arc, way, text);
        return;
    }
    if (IsInLine(dimension)) {
        DrawRoundLevel(paint, dimension, value, arc, text);
        return;
    }
    const double width = DimensionTextWidth(dimension, value);
    const Vec2 rim = Add(center, Mul(way, radius));
    if (Distance(center, text) < radius) {
        const bool whole = dimension.kind == DimensionKind::Diameter && IsOnArc(arc, Mul(way, -1.0));
        const Vec2 start = whole ? Sub(center, Mul(way, radius)) : center;
        if (dimension.jog && !whole) {
            // The line ends beside the text with a fold, because the center is too far away to show.
            const Vec2 fold = Sub(text, Mul(way, 0.5 * width + 2.0));
            const Vec2 back = Add(fold, Add(Mul(way, -1.5), Mul(drawing::detail::Left(way), 5.0)));
            paint.Line(Pen::Thin, rim, fold);
            paint.Line(Pen::Thin, fold, back);
            paint.Line(Pen::Thin, back, Sub(back, Mul(way, 8.0)));
        } else {
            paint.Line(Pen::Thin, start, rim);
        }
        paint.Arrow(rim, way);
        if (whole) {
            paint.Arrow(start, Mul(way, -1.0));
        }
        const double angle = Readable(std::atan2(way.v, way.u));
        const Vec2 up{-std::sin(angle), std::cos(angle)};
        DrawDimensionText(paint, dimension, value, Add(text, Mul(up, kTextLift)), angle);
        return;
    }
    // Outside, the arrow points at the center and the text stands on a level shoulder.
    const double side = text.u >= rim.u ? -1.0 : 1.0;
    const Vec2 shoulder{text.u + side * (0.5 * width + 1.0), text.v};
    const Vec2 leader = NearestOnArc(arc, Distance(shoulder, center) > radius ? Unit(Sub(shoulder, center)) : way);
    const Vec2 tip = Add(center, Mul(leader, radius));
    paint.Arrow(tip, Mul(leader, -1.0));
    paint.Line(Pen::Thin, tip, shoulder);
    paint.Line(Pen::Thin, shoulder, {text.u - side * 0.5 * width, text.v});
    DrawDimensionText(paint, dimension, value, {text.u, text.v + kTextLift}, 0.0);
}

/// The arrow at the end of an arc. It follows the arc, so it leans inward. `turn` is 1 for
/// counter-clockwise and -1 for clockwise.
void DrawArcArrow(Painter& paint, const Vec2& center, double radius, double angle, double turn) {
    const double leaned = angle - turn * 0.5 * paint.Look().arrow / radius;
    paint.Arrow(Polar(center, radius, angle), {-turn * std::sin(leaned), turn * std::cos(leaned)});
}

/// ASME: an arc with arrows at both ends that stops at both sides of its text. Returns the middle of the text.
Vec2 DrawBrokenArc(Painter& paint, const Dimension& dimension, double value, const Vec2& center, double radius, double first, double sweep, const Vec2& text) {
    const double middle = first + 0.5 * sweep;
    const double at = middle + std::remainder(std::atan2(text.v - center.v, text.u - center.u) - middle, 2.0 * kPi);
    const Vec2 half = HalfOfText(dimension, value);
    // The arc bends around the text, so it may leave the text later than its tangent does.
    const auto gapAt = [&](double angle) {
        constexpr double kClear = 1.0;
        constexpr double kStep = 0.1;
        const Vec2 inner = Polar(center, radius, angle);
        double gap = GapFor(half, {-std::sin(angle), std::cos(angle)});
        const auto isInText = [&](double turn) {
            const Vec2 away = Sub(Polar(center, radius, angle + turn), inner);
            return std::abs(away.u) < half.u + 0.5 * kClear && std::abs(away.v) < half.v + 0.5 * kClear;
        };
        while (gap < kPi * radius && (isInText(gap / radius) || isInText(-gap / radius))) {
            gap += kStep;
        }
        return gap;
    };
    auto line = Break(radius * sweep, radius * (at - first), gapAt(at), dimension.look.arrow);
    line = Break(radius * sweep, radius * (at - first), gapAt(first + line.text / radius), dimension.look.arrow); // The text may have moved to another slope.
    for (const auto& [start, end] : line.lines) {
        paint.Draw(Pen::Thin, Arc(center, radius, first + start / radius, (end - start) / radius));
    }
    DrawArcArrow(paint, center, radius, first, line.arrowsInside ? -1.0 : 1.0);
    DrawArcArrow(paint, center, radius, first + sweep, line.arrowsInside ? 1.0 : -1.0);
    const Vec2 place = Polar(center, radius, first + line.text / radius);
    DrawLevelText(paint, dimension, value, place);
    return place;
}

/// An arc beside the one that is measured, and a small arc over the number.
void DrawArcLength(Painter& paint, const Dimension& dimension, double value, const AnchorPlace& arc, const Vec2& text) {
    const Vec2 center = arc.from;
    const double radius = std::max(Distance(center, text), 1.0);
    for (const double angle : {arc.start, arc.start + arc.sweep}) {
        const double side = radius >= arc.radius ? 1.0 : -1.0;
        if (std::abs(radius - arc.radius) > dimension.look.gap) {
            paint.Extension(Polar(center, arc.radius + side * dimension.look.gap, angle), Polar(center, std::max(0.0, radius + side * dimension.look.overshoot), angle));
        }
    }
    Vec2 at{text.u, text.v + kTextLift};
    if (IsInLine(dimension)) {
        at = DrawBrokenArc(paint, dimension, value, center, radius, arc.start, arc.sweep, text);
        at.v += HalfOfText(dimension, value).v - dimension.look.height;
    } else {
        paint.Draw(Pen::Thin, Arc(center, radius, arc.start, arc.sweep));
        DrawArcArrow(paint, center, radius, arc.start, -1.0);
        DrawArcArrow(paint, center, radius, arc.start + arc.sweep, 1.0);
        DrawDimensionText(paint, dimension, value, at, 0.0);
    }
    constexpr double kHigh = 1.2; // Of the small arc
    const double half = 0.5 * TextWidth(LengthNumber(value, dimension.unit, dimension.decimals, dimension.standard), dimension.look.height);
    const double bow = (half * half + kHigh * kHigh) / (2.0 * kHigh);
    const double open = std::asin(std::min(1.0, half / bow));
    paint.Draw(Pen::Thin, Arc({at.u, at.v + dimension.look.height + 0.8 + kHigh - bow}, bow, 0.5 * kPi - open, 2.0 * open));
}

/// A line from the place to its number, which stands behind the end of the line. The line steps aside
/// when the number does.
void DrawOrdinate(Painter& paint, const Dimension& dimension, double value, const Vec2& place, const Vec2& text) {
    const bool upright = dimension.kind == DimensionKind::OrdinateX;
    const Vec2 along = upright ? Vec2{0.0, 1.0} : Vec2{1.0, 0.0};
    const Vec2 out = Mul(along, Dot(Sub(text, place), along) < 0.0 ? -1.0 : 1.0);
    const double length = Dot(Sub(text, place), out);
    const Vec2 straight = Add(place, Mul(out, length));
    const Vec2 start = Add(place, Mul(out, std::min(dimension.look.gap, length)));
    if (Distance(straight, text) < 0.05) {
        paint.Extension(start, text);
    } else {
        const double bend = std::max(length - 6.0, std::min(dimension.look.gap, length));
        const Vec2 first = Add(place, Mul(out, bend));
        const Vec2 second = Sub(text, Mul(out, std::min(2.0, 0.3 * length)));
        paint.Extension(start, first);
        paint.Extension(first, second);
        paint.Extension(second, text);
    }
    const double angle = Readable(std::atan2(along.v, along.u));
    if (IsInLine(dimension)) { // Only numbers without a dimension line follow their line.
        DrawLevelText(paint, dimension, value, Add(text, Mul(out, 1.0 + HalfOfText(dimension, value).u)), angle);
        return;
    }
    const Vec2 up{-std::sin(angle), std::cos(angle)};
    const Vec2 middle = Add(text, Mul(out, 1.0 + 0.5 * DimensionTextWidth(dimension, value)));
    DrawDimensionText(paint, dimension, value, Sub(middle, Mul(up, 0.5 * dimension.look.height)), angle);
}

void DrawAngle(Painter& paint, const Dimension& dimension, double value, const AnchorPlace& a, const AnchorPlace& b,
               const Vec2& text) {
    const Vec2 wayA = Sub(a.to, a.from);
    const Vec2 wayB = Sub(b.to, b.from);
    const Vec2 meet = Add(a.from, Mul(wayA, Cross(Sub(b.from, a.from), wayB) / Cross(wayA, wayB)));
    const double radius = std::max(Distance(meet, text), 1.0);
    // The two directions around the text, in counter-clockwise order.
    const double towardText = std::atan2(text.v - meet.v, text.u - meet.u);
    double before = -2.0 * kPi;
    double after = 2.0 * kPi;
    const AnchorPlace* lineBefore = &a;
    const AnchorPlace* lineAfter = &b;
    for (const auto* line : {&a, &b}) {
        for (const double half : {0.0, kPi}) {
            const Vec2 way = Sub(line->to, line->from);
            double turn = std::remainder(std::atan2(way.v, way.u) + half - towardText, 2.0 * kPi);
            if (turn <= 0.0 && turn > before) {
                before = turn;
                lineBefore = line;
            }
            if (turn > 0.0 && turn < after) {
                after = turn;
                lineAfter = line;
            }
        }
    }
    for (const auto& [line, turn] : {std::pair{lineBefore, before}, std::pair{lineAfter, after}}) {
        const Vec2 way{std::cos(towardText + turn), std::sin(towardText + turn)};
        const double reach = std::max(Dot(Sub(line->from, meet), way), Dot(Sub(line->to, meet), way));
        const double begin = std::min(Dot(Sub(line->from, meet), way), Dot(Sub(line->to, meet), way));
        if (radius > reach) {
            paint.Extension(Add(meet, Mul(way, std::max(reach, 0.0) + dimension.look.gap)), Add(meet, Mul(way, radius + dimension.look.overshoot)));
        } else if (radius < begin) {
            paint.Extension(Add(meet, Mul(way, begin - dimension.look.gap)), Add(meet, Mul(way, radius - dimension.look.overshoot)));
        }
    }
    const double first = towardText + before;
    const double last = towardText + after;
    if (IsInLine(dimension)) {
        DrawBrokenArc(paint, dimension, value, meet, radius, first, last - first, text);
        return;
    }
    paint.Draw(Pen::Thin, Arc(meet, radius, first, last - first));
    DrawArcArrow(paint, meet, radius, first, -1.0);
    DrawArcArrow(paint, meet, radius, last, 1.0);
    DrawDimensionText(paint, dimension, value, {text.u, text.v + kTextLift}, 0.0);
}

void DrawDimension(const View& view, const ViewGeometry& geometry, const Dimension& dimension, SheetGraphics& out) {
    Painter paint(out, dimension.id, dimension.look);
    const Vec2 text = ToSheet(view, dimension.textAt);
    const auto value = Measure(geometry, dimension);
    if (!value) {
        out.lost.push_back(dimension.id);
        paint.Text(dimension.prefix + "?" + dimension.suffix, {text.u, text.v + kTextLift}, dimension.look.height, Align::Center);
        for (const auto& anchor : dimension.anchors) {
            paint.Line(Pen::Thin, text, ToSheet(view, anchor.last));
        }
        return;
    }
    std::vector<AnchorPlace> places = *PlacesOf(geometry, dimension);
    for (auto& place : places) {
        place.from = ToSheet(view, place.from);
        place.to = ToSheet(view, place.to);
        place.radius *= view.scale;
    }
    DrawSize(paint, dimension, *value, places, text);
}

/// Whether a crop left out all edges that something is tied to. What was cropped away needs no sizes.
bool IsCroppedAway(const View& view, const ViewGeometry& geometry, const std::vector<Anchor>& anchors) {
    return view.crop && !geometry.pending && std::all_of(anchors.begin(), anchors.end(), [&](const Anchor& anchor) {
               const SourceEdge* edge = geometry.Find(anchor.body, anchor.edge);
               return edge && std::none_of(edge->points.begin(), edge->points.end(), [&](const Vec2& p) { return view.crop->Contains(p, 1.0e-3); });
           });
}

void DrawNote(const Sheet& sheet, const Note& note, const Model& model, const DocumentInfo& info, SheetGraphics& out) {
    Painter paint(out, note.id, DimensionStyleOf(out.styles, 0));
    const double height = note.height > 0.0 ? note.height : TextStyleOf(out.styles, note.style).height;
    paint.SetFont(TextStyleOf(out.styles, note.style));
    const View* view = FindView(sheet, note.view);
    const auto standard = info.standard;
    if (view && note.kind != NoteKind::Text) {
        const auto geometry = model.Geometry(sheet, *view);
        if (geometry->pending || IsCroppedAway(*view, *geometry, note.anchors)) {
            return;
        }
        const auto text = TextOf(note, *geometry, info.unit, standard);
        const auto tip = TipOf(note, *geometry, FromSheet(*view, note.at));
        if (!text) {
            out.lost.push_back(note.id);
        }
        const std::string shown = text.value_or("?");
        const auto& last = note.anchors.front().last;
        DrawText(paint, standard == DimensionStandard::Asme ? WithSigns(shown) : shown, height, note.at, ToSheet(*view, tip.value_or(last)));
        return;
    }
    DrawText(paint, standard == DimensionStandard::Asme ? WithSigns(note.text) : note.text, height, note.at, note.tip && view ? std::optional(ToSheet(*view, *note.tip)) : std::nullopt);
}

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

/// Puts the items on their layers, and leaves out what is on one that is not shown.
void PutOnLayers(const Sheet& sheet, SheetGraphics& out) {
    const auto sort = [&](auto& things, const auto& penOf) {
        for (auto& each : things) {
            if (const auto it = sheet.layers.find(each.owner); each.owner != 0 && it != sheet.layers.end()) {
                each.layer = it->second;
            }
        }
        std::erase_if(things, [&](const auto& each) { return !LookOf(out.styles, penOf(each), each.layer).isShown; });
    };
    sort(out.strokes, [](const Stroke& stroke) { return stroke.pen; });
    sort(out.labels, [](const Label&) { return Pen::Text; });
    sort(out.fills, [](const Fill&) { return Pen::Thin; });
}

} // namespace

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

Vec2 HalfOfText(const Dimension& dimension, double value) {
    const auto texts = SignedTexts(dimension, value);
    const double stack = std::max(TextWidth(texts.upper, dimension.look.height), TextWidth(texts.lower, dimension.look.height));
    const double width = TextWidth(texts.before, dimension.look.height) + stack + TextWidth(texts.after, dimension.look.height);
    const double height = texts.upper.empty() ? dimension.look.height : 2.0 * dimension.look.height + kBetweenLimits;
    const double edge = dimension.basic ? 1.0 : 0.0;
    return {0.5 * width + edge, 0.5 * height + edge};
}

double Readable(double angle) {
    while (angle > kPi / 2.0 + 1.0e-6) {
        angle -= kPi;
    }
    while (angle <= -kPi / 2.0 + 1.0e-6) {
        angle += kPi;
    }
    return angle;
}

void DrawSize(Painter& paint, const Dimension& dimension, double value, const std::vector<AnchorPlace>& places, const Vec2& text) {
    switch (dimension.kind) {
    case DimensionKind::Radius:
    case DimensionKind::Diameter:
        DrawRound(paint, dimension, value, places[0], text);
        break;
    case DimensionKind::ArcLength:
        DrawArcLength(paint, dimension, value, places[0], text);
        break;
    case DimensionKind::OrdinateX:
    case DimensionKind::OrdinateY:
        DrawOrdinate(paint, dimension, value, places[1].from, text);
        break;
    case DimensionKind::Angle:
        DrawAngle(paint, dimension, value, places[0], places[1], text);
        break;
    default:
        DrawLinear(paint, dimension, value, places[0], places[1], text);
        break;
    }
}

void DrawText(Painter& paint, const std::string& text, double height, const Vec2& at, const std::optional<Vec2>& tip) {
    std::istringstream lines(text);
    double width = 0.0;
    int row = 0;
    for (std::string line; std::getline(lines, line); ++row) {
        paint.Text(line, {at.u, at.v - row * height * 1.6}, height);
        width = std::max(width, TextWidth(line, height));
    }
    if (tip) {
        const double middle = at.v + 0.5 * height;
        paint.Leader(*tip, {at.u - 1.5, middle}, {at.u + width + 1.5, middle});
    }
}

double TextWidth(std::string_view text, double height, bool bold) {
    double units = 0.0;
    double signs = 0.0;
    for (const auto& piece : SplitText(text)) {
        signs += SignWidth(piece.sign, height);
        for (const char c : piece.text) {
            const auto byte = static_cast<unsigned char>(c);
            if ((byte & 0xC0U) == 0x80U) {
                continue; // Continues the character before it
            }
            units += byte >= 32 && byte < 127 ? kWidths[byte - 32U] : 778; // The widest of these is the diameter sign
        }
    }
    return units / 1000.0 * FontSize(height) * (bold ? 1.08 : 1.0) + signs;
}

double MainScale(const Sheet& sheet) {
    if (sheet.views.empty()) { // A sheet for a cable has none.
        const auto cable = std::find_if(sheet.tables.begin(), sheet.tables.end(), [](const Table& t) { return t.kind == TableKind::Harness; });
        return cable == sheet.tables.end() ? 1.0 : cable->scale;
    }
    return sheet.views.front().scale;
}

DocumentInfo InfoOf(DocumentInfo info, std::optional<int> source) {
    const auto it = source ? info.sources.find(*source) : info.sources.begin();
    if (it != info.sources.end()) {
        info.parts = std::move(it->second.parts);
        info.density = it->second.density;
        info.versions = std::move(it->second.versions);
        info.cuts = std::move(it->second.cuts);
    }
    info.sources.clear();
    return info;
}

DocumentInfo InfoOf(DocumentInfo info, const Sheet& sheet, const View& view) {
    info = InfoOf(std::move(info), SourceOf(sheet, view));
    KeepBodies(info, BodiesOf(sheet, view));
    return info;
}

void KeepBodies(DocumentInfo& info, const std::vector<std::string>& bodies) {
    if (bodies.empty()) {
        return;
    }
    const std::set<std::string> kept(bodies.begin(), bodies.end());
    // How many of `count` things are left, when each of them has the same share of the bodies.
    const auto left = [&](const std::vector<std::string>& of, int count) {
        const auto found = std::count_if(of.begin(), of.end(), [&](const std::string& body) { return kept.contains(body); });
        return found == 0 ? 0 : std::max(1, static_cast<int>(std::lround(static_cast<double>(count) * static_cast<double>(found) / static_cast<double>(of.size()))));
    };
    for (std::size_t i = 0; i < info.parts.size(); ++i) {
        info.parts[i].item = ItemOf(info.parts, i); // The same number as on the sheets that show everything
    }
    for (auto& part : info.parts) {
        const int all = QuantityOf(part);
        part.count = left(part.bodies, all);
        if (part.count != all && part.mass > 0.0) {
            part.values["totalMass"] = MassText(part.count * part.mass);
        }
    }
    std::erase_if(info.parts, [](const Part& part) { return part.count == 0; });
    for (auto& cut : info.cuts) {
        cut.quantity = left(cut.bodies, cut.quantity);
    }
    std::erase_if(info.cuts, [](const CutPart& cut) { return cut.quantity == 0; });
}

std::string MassText(double kilograms) {
    return kilograms <= 0.0 ? std::string() : kilograms < 1.0 ? NumberText(1000.0 * kilograms, 1) + " g"
                                                              : NumberText(kilograms, 3) + " kg";
}

void SetSource(int source, std::vector<ModelBody>& bodies, std::vector<Arrangement>& arrangements, std::vector<FlatSheet>& flats) {
    const std::string prefix = SourcePrefix(source);
    for (auto& body : bodies) {
        body.id = prefix + body.id;
    }
    for (auto& arrangement : arrangements) {
        std::map<std::string, Vec3> moved;
        for (const auto& [body, by] : arrangement.moved) {
            moved[prefix + body] = by;
        }
        arrangement.moved = std::move(moved);
        std::set<std::string> hidden;
        for (const auto& body : arrangement.hidden) {
            hidden.insert(prefix + body);
        }
        arrangement.hidden = std::move(hidden);
    }
    for (auto& flat : flats) {
        flat.body = prefix + flat.body;
    }
}

void SetSource(int source, DocumentInfo& info) {
    const std::string prefix = SourcePrefix(source);
    for (auto& part : info.parts) {
        for (auto& body : part.bodies) {
            body = prefix + body;
        }
    }
    for (auto& cut : info.cuts) {
        for (auto& body : cut.bodies) {
            body = prefix + body;
        }
    }
    for (auto& harness : info.harnesses) {
        harness.id = prefix + harness.id;
    }
}

SheetGraphics Compose(const Drawing& drawing, std::size_t index, const Model& model, const DocumentInfo& known) {
    SheetGraphics out;
    const Sheet& sheet = drawing.sheets.at(index);
    DocumentInfo info = known;
    info.standard = drawing.standard;
    out.styles = drawing.styles;
    info.parts = InOrder(std::move(info.parts), drawing.partOrder);
    for (auto& [id, source] : info.sources) {
        source.parts = InOrder(std::move(source.parts), drawing.partOrder);
    }
    out.width = sheet.width;
    out.height = sheet.height;
    DrawTitleBlock(drawing, index, info, out);
    for (const auto& picture : sheet.pictures) {
        out.pictures.push_back({picture.id, picture.at, Add(picture.at, {picture.width, picture.height}), nullptr, picture.data});
    }
    for (const auto& view : sheet.views) {
        const auto geometry = model.Geometry(sheet, view);
        if (view.shaded) {
            if (auto pixels = model.Shading(sheet, view); pixels && pixels->width > 0) {
                out.pictures.push_back({view.id, ToSheet(view, geometry->low), ToSheet(view, geometry->high), std::move(pixels), nullptr});
            }
        }
        DrawView(sheet, view, *geometry, drawing.standard, out);
        if (view.bendNotes && !geometry->bends.empty()) {
            const bool hasTable = std::any_of(sheet.tables.begin(), sheet.tables.end(), [&](const Table& t) { return t.kind == TableKind::Bends && t.view == view.id; });
            DrawBendNotes(view, *geometry, info, hasTable, out);
        }
    }
    for (const auto& view : sheet.views) {
        if (const View* parent = FindView(sheet, view.parent)) {
            DrawOrigin(drawing, *parent, view, out);
        }
    }
    for (const auto& view : sheet.views) {
        for (const auto& slice : view.slices) {
            if (const View* source = FindView(sheet, slice.source)) {
                const Vec2 from = ToSheet(*source, slice.from);
                const Vec2 to = ToSheet(*source, slice.to);
                Painter(out, source->id).Line(Pen::Center, from, to);
            }
        }
    }
    for (const auto& view : sheet.views) {
        if (view.annotations && ArrangementOf(sheet, view) == 0 && !IsUnfolded(view)) { // They stand where the parts belong.
            DrawAnnotations(model.Annotations(sheet, view), view, info.standard, out);
        }
    }
    for (const auto& dimension : sheet.dimensions) {
        const View* view = FindView(sheet, dimension.view);
        if (const auto geometry = view ? model.Geometry(sheet, *view) : nullptr; geometry && !geometry->pending && !IsCroppedAway(*view, *geometry, dimension.anchors)) {
            auto shown = dimension;
            shown.unit = info.unit;
            shown.standard = info.standard;
            shown.look = DimensionStyleOf(drawing.styles, dimension.style);
            DrawDimension(*view, *geometry, shown, out);
        }
    }
    ClearCrossings(sheet, out.strokes);
    if (drawing.styles.clearsTexts) {
        ClearTexts(sheet, out);
    }
    for (const auto& center : sheet.centers) {
        if (const View* view = FindView(sheet, center.view)) {
            DrawCenter(*view, *model.Geometry(sheet, *view), center, out);
        }
    }
    for (const auto& sketch : sheet.sketches) {
        DrawSketch(FindView(sheet, sketch.view), sketch, out);
    }
    for (const auto& note : sheet.notes) {
        DrawNote(sheet, note, model, info, out);
    }
    for (const auto& symbol : sheet.symbols) {
        const View* view = FindView(sheet, symbol.view);
        if (std::holds_alternative<OwnSign>(symbol.sign)) {
            DrawOwnSymbol(drawing, index, view, symbol, InfoOf(info, view ? std::optional(SourceOf(sheet, *view)) : std::nullopt), out);
        } else if (view) {
            DrawSymbol(*view, symbol, InfoOf(info, sheet, *view), out);
        }
    }
    for (const auto& table : sheet.tables) {
        const View* view = FindView(sheet, table.view);
        const auto geometry = view ? model.Geometry(sheet, *view) : nullptr;
        const int first = info.sources.empty() ? 0 : info.sources.begin()->first;
        DrawTable(sheet, table, geometry.get(), view ? InfoOf(info, sheet, *view) : InfoOf(info, std::nullopt), view ? model.Annotations(sheet, *view) : model.Annotations(first), out);
    }
    PutOnLayers(sheet, out);
    for (const auto& line : sheet.magnets) {
        out.guides.push_back({line.id, line.from, line.to});
    }
    return out;
}

// --- Placing views without the user ---

namespace {

constexpr double kApart = 25.0; // Between views, with room for dimensions
constexpr double kClear = 5.0;  // Between other things

struct Room {
    double width;
    double height;
};

Room FreeRoom(const Sheet& sheet) {
    const auto [low, high] = FreeArea(sheet);
    return {high.u - low.u, high.v - low.v};
}

Vec2 SizeOf(const ViewGeometry& geometry) {
    return Sub(geometry.high, geometry.low);
}

/// The place that a view takes up on the sheet.
Area AreaOf(const Sheet& sheet, const Model& model, const View& view) {
    const auto geometry = model.Geometry(sheet, view);
    const Vec2 a = ToSheet(view, geometry->low);
    const Vec2 b = ToSheet(view, geometry->high);
    return {view.id, {std::min(a.u, b.u), std::min(a.v, b.v)}, {std::max(a.u, b.u), std::max(a.v, b.v)}};
}

/// Whether there is less than `gap` between them.
bool AreClose(const Area& a, const Area& b, double gap) {
    return a.low.u < b.high.u + gap && b.low.u < a.high.u + gap && a.low.v < b.high.v + gap && b.low.v < a.high.v + gap;
}

bool IsInFrame(const Sheet& sheet, const Area& area) {
    constexpr double kEnough = kFrameMargin - 1.0e-6;
    return area.low.u >= kEnough && area.low.v >= kEnough && area.high.u <= sheet.width - kEnough && area.high.v <= sheet.height - kEnough;
}

double LargestScale(double wide, double high, const Room& room) {
    for (const double scale : kScales) {
        if (wide * scale <= room.width && high * scale <= room.height) {
            return scale;
        }
    }
    return 0.0;
}

} // namespace

double SuggestScale(const Sheet& sheet, const Model& model, const View& base, bool withNeighbours) {
    Sheet scratch;
    View view;
    view.arrangement = base.arrangement;
    view.bodies = base.bodies;
    view.source = base.source;
    view.frame = base.frame;
    const Vec2 size = SizeOf(*model.Geometry(scratch, view));
    Room room = FreeRoom(sheet);
    double depth = 0.0;
    if (withNeighbours) {
        view.frame = {base.frame.right, Mul(TowardViewer(base.frame), -1.0)};
        depth = SizeOf(*model.Geometry(scratch, view)).v;
    }
    const double gaps = withNeighbours ? 3.0 : 2.0;
    room.width -= gaps * kApart;
    room.height -= gaps * kApart;
    const double scale = LargestScale(size.u + depth, size.v + depth, room);
    return scale > 0.0 ? scale : kScales.back();
}

Vec2 FreeCenter(const Sheet& sheet) {
    const auto [low, high] = FreeArea(sheet);
    return Middle(low, high);
}

std::vector<Area> TakenAreas(const Drawing& drawing, std::size_t sheet, const Model& model, const DocumentInfo& info) {
    const auto graphics = Compose(drawing, sheet, model, info);
    std::map<int, Area> areas;
    const auto take = [&](int owner, const Vec2& at, const Vec2& half) {
        if (owner == 0) {
            return; // The frame and the title block
        }
        const Vec2 low = Sub(at, half);
        const Vec2 high = Add(at, half);
        auto& area = areas.try_emplace(owner, Area{owner, low, high}).first->second;
        area.low = {std::min(area.low.u, low.u), std::min(area.low.v, low.v)};
        area.high = {std::max(area.high.u, high.u), std::max(area.high.v, high.v)};
    };
    for (const auto& stroke : graphics.strokes) {
        for (const auto& point : stroke.curve.points) {
            take(stroke.owner, point, {});
        }
    }
    for (const auto& label : graphics.labels) {
        const double wide = TextWidth(label.text, label.height, label.bold);
        const double from = label.align == Align::Left ? 0.0 : label.align == Align::Right ? -wide
                                                                                           : -0.5 * wide;
        const Vec2 along = Polar({}, 1.0, label.angle);
        const Vec2 half{0.5 * label.height, 0.5 * label.height};
        const Vec2 start = Add(label.at, Mul(Left(along), 0.5 * label.height));
        take(label.owner, Add(start, Mul(along, from)), half);
        take(label.owner, Add(start, Mul(along, from + wide)), half);
    }
    for (const auto& area : graphics.areas) {
        take(area.owner, area.low, {});
        take(area.owner, area.high, {});
    }
    for (const auto& picture : graphics.pictures) {
        take(picture.owner, picture.low, {});
        take(picture.owner, picture.high, {});
    }
    std::vector<Area> out;
    for (const auto& [owner, area] : areas) {
        out.push_back(area);
    }
    return out;
}

bool HaveRoom(const Sheet& sheet, const Model& model, const std::vector<int>& views, const std::vector<Area>& taken) {
    const auto [low, high] = TitleBlockArea(sheet);
    std::vector<Area> others = taken;
    others.push_back({0, low, high});
    for (const int id : views) {
        const auto area = AreaOf(sheet, model, *FindView(sheet, id));
        if (!IsInFrame(sheet, area) || std::any_of(others.begin(), others.end(), [&](const Area& other) { return AreClose(area, other, kClear); })) {
            return false;
        }
        others.push_back(area);
    }
    return true;
}

double ScaleWithRoom(double wanted, const std::function<bool(double)>& hasRoom) {
    for (const double scale : kScales) {
        if (scale <= wanted * (1.0 + 1.0e-9) && scale >= 0.099 * wanted && hasRoom(scale)) {
            return scale;
        }
    }
    return wanted;
}

void MoveToFreePlace(Drawing& drawing, std::size_t sheet, int table, const Model& model, const DocumentInfo& info) {
    auto taken = TakenAreas(drawing, sheet, model, info);
    const auto own = std::find_if(taken.begin(), taken.end(), [&](const Area& area) { return area.owner == table; });
    if (own == taken.end()) {
        return;
    }
    const Area start = *own;
    taken.erase(own);
    Sheet& on = drawing.sheets[sheet];
    const auto [blockLow, blockHigh] = TitleBlockArea(on);
    const Area block{0, blockLow, blockHigh};
    const auto isFree = [&](const Area& area) {
        return IsInFrame(on, area) && !AreClose(area, block, -1.0e-6) && std::none_of(taken.begin(), taken.end(), [&](const Area& other) { return AreClose(area, other, kClear); });
    };
    // Nothing moves a table that is too large for the frame.
    const Vec2 size = Sub(start.high, start.low);
    const Vec2 room{on.width - 2.0 * kFrameMargin - size.u, on.height - 2.0 * kFrameMargin - size.v};
    if (isFree(start) || room.u < 0.0 || room.v < 0.0) {
        return;
    }
    constexpr int kSteps = 60;
    std::optional<Vec2> best;
    for (int i = 0; i <= kSteps; ++i) {
        for (int j = 0; j <= kSteps; ++j) {
            const Vec2 low{kFrameMargin + room.u * i / kSteps, kFrameMargin + room.v * j / kSteps};
            const bool isNearer = !best || Distance(low, start.low) < Distance(*best, start.low);
            if (isNearer && isFree({table, low, Add(low, size)})) {
                best = low;
            }
        }
    }
    if (best) {
        auto& at = FindTable(on, table)->at;
        at = Add(at, Sub(*best, start.low));
    }
}

Vec2 FreeCenter(const Sheet& sheet, const Model& model, const View& view, const std::vector<Area>& taken) {
    const Vec2 middle = FreeCenter(sheet);
    const Vec2 size = Mul(SizeOf(*model.Geometry(sheet, view)), view.scale);
    std::vector<Area> views;
    for (const auto& other : sheet.views) {
        views.push_back(AreaOf(sheet, model, other));
    }
    const Room room = FreeRoom(sheet);
    const Vec2 reach{0.5 * (room.width - size.u), 0.5 * (room.height - size.v)}; // How far it can go from the middle
    Vec2 best = middle;
    double nearest = std::numeric_limits<double>::max();
    constexpr int kSteps = 20;
    for (int i = -kSteps; i <= kSteps; ++i) {
        for (int j = -kSteps; j <= kSteps; ++j) {
            const Vec2 way{std::max(0.0, reach.u) * i / kSteps, std::max(0.0, reach.v) * j / kSteps};
            const Vec2 at = Add(middle, way);
            const double distance = std::hypot(way.u, way.v);
            const Area area{0, Sub(at, Mul(size, 0.5)), Add(at, Mul(size, 0.5))};
            const bool isFree = std::none_of(views.begin(), views.end(), [&](const Area& other) { return AreClose(area, other, kApart); }) &&
                                std::none_of(taken.begin(), taken.end(), [&](const Area& other) { return AreClose(area, other, kClear); });
            if (isFree && distance < nearest) {
                nearest = distance;
                best = at;
            }
        }
    }
    return best;
}

double DetailScale(double parentScale) {
    double best = kScales.front();
    for (const double scale : kScales) {
        if (scale > 1.5 * parentScale) {
            best = scale; // The last one is the smallest that enlarges enough.
        }
    }
    return best;
}

int PlaceView(Drawing& drawing, Sheet& sheet, const Model& model, View view, const Vec2& center) {
    const int id = AddView(drawing, sheet, std::move(view));
    View& placed = *FindView(sheet, id);
    placed.at = Add(placed.at, Sub(center, ToSheet(placed, model.Geometry(sheet, placed)->Center())));
    UpdateDependents(drawing, sheet); // Puts it in line with its parent.
    return id;
}

kernel::Result<bool> AddStandardViews(Drawing& drawing, Sheet& sheet, const Model& model) {
    View front;
    front.hiddenLines = true;
    front.scale = 0.0;
    front.frame = FrameOf(StandardView::Front);
    return AddStandardViews(drawing, sheet, model, front);
}

kernel::Result<bool> AddStandardViews(Drawing& drawing, Sheet& sheet, const Model& model, View front) {
    using Out = kernel::Result<bool>;
    if (model.Empty()) {
        return Out::Failure("Add a body first");
    }
    // The model keeps no geometry that is still being worked out, so each of these holds on to its own.
    const auto face = model.Geometry(sheet, front);
    if (!face->error.empty()) {
        return Out::Failure(face->error);
    }
    if (front.scale <= 0.0) {
        front.scale = SuggestScale(sheet, model, front, true);
    }
    const Vec2 size = SizeOf(*face);
    View above;
    above.arrangement = front.arrangement;
    above.source = front.source;
    above.bodies = front.bodies;
    above.frame = {front.frame.right, Mul(TowardViewer(front.frame), -1.0)};
    const double depth = SizeOf(*model.Geometry(sheet, above)).v;
    const Room room = FreeRoom(sheet);
    const double wide = (size.u + depth) * front.scale;
    const double high = (size.v + depth) * front.scale;
    if (wide > room.width || high > room.height) {
        return Out::Failure("These views do not fit on the sheet at " + ScaleText(front.scale));
    }

    // Equal space around and between the views.
    const double gapU = (room.width - wide) / 3.0;
    const double gapV = (room.height - high) / 3.0;
    const bool third = drawing.projection == Projection::ThirdAngle;
    const double bottom = FreeArea(sheet)[0].v + gapV;
    const double faceLow = third ? bottom : bottom + depth * front.scale + gapV;
    front.at = {kFrameMargin + gapU - face->low.u * front.scale, faceLow - face->low.v * front.scale};
    const int parent = AddView(drawing, sheet, front);

    const auto add = [&](const Vec2& direction, double low, bool upright) {
        View view;
        view.kind = ViewKind::Projected;
        view.hiddenLines = front.hiddenLines;
        view.tangentEdges = front.tangentEdges;
        view.threads = front.threads;
        view.shaded = front.shaded;
        view.parent = parent;
        view.scaleOfParent = true;
        view.direction = direction;
        const int id = AddView(drawing, sheet, view);
        View& placed = *FindView(sheet, id);
        const auto shown = model.Geometry(sheet, placed);
        placed.at = upright ? Vec2{front.at.u, low - shown->low.v * placed.scale} : Vec2{low - shown->low.u * placed.scale, front.at.v};
    };
    const double sideLow = kFrameMargin + gapU + size.u * front.scale + gapU;
    const double otherLow = third ? faceLow + size.v * front.scale + gapV : bottom;
    add({0.0, third ? 1.0 : -1.0}, otherLow, true);
    add({1.0, 0.0}, sideLow, false);

    View corner;
    corner.arrangement = front.arrangement;
    corner.source = front.source;
    corner.bodies = front.bodies;
    // The corner between the three straight views, whichever side of the model the first one shows.
    const Vec3 toward = Unit(Add(Add(TowardViewer(front.frame), front.frame.right), front.frame.up));
    corner.frame.right = Unit(Cross(front.frame.up, toward));
    corner.frame.up = Cross(toward, corner.frame.right);
    corner.pictorial = true;
    corner.shaded = front.shaded;
    const auto solid = model.Geometry(sheet, corner);
    const Vec2 solidSize = SizeOf(*solid);
    const Room cell{sheet.width - kFrameMargin - sideLow, depth * front.scale + gapV};
    corner.scale = std::min(front.scale, std::max(LargestScale(solidSize.u, solidSize.v, {cell.width - 10.0, cell.height - 10.0}),
                                                  kScales.back()));
    const Vec2 center{sideLow - 0.5 * gapU + 0.5 * (cell.width + 0.5 * gapU), otherLow + 0.5 * depth * front.scale};
    corner.at = Sub(center, Mul(solid->Center(), corner.scale));
    AddView(drawing, sheet, corner);
    return Out::Success(true);
}

} // namespace spark3d::drawing
