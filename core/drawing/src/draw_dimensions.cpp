// How a dimension is drawn: its lines, arrows and text, after ASME or ISO.
#include "spark3d/drawing/sheet_graphics.hpp"

#include "glyphs.hpp"
#include "painter.hpp"
#include "sheet_parts.hpp"
#include "spark3d/drawing/dimensions.hpp"
#include "vec.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace spark3d::drawing {

using namespace detail;

namespace {

constexpr double kTextLift = 1.0;  // Between a dimension line and its text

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

} // namespace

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

} // namespace spark3d::drawing
