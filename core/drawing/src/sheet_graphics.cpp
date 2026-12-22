#include "spark3d/drawing/sheet_graphics.hpp"

#include "spark3d/drawing/dimensions.hpp"
#include "painter.hpp"
#include "vec.hpp"

#include <algorithm>
#include <cmath>
#include <sstream>

namespace spark3d::drawing {

using namespace detail;

namespace {

constexpr double kGap = 1.0;       // Between the part and an extension line
constexpr double kOvershoot = 1.5; // Of an extension line past the arrow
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

bool IsLeftOut(const View& view, const Vec2& at) {
    return std::any_of(view.breaks.begin(), view.breaks.end(), [&](const ViewBreak& part) {
        const double place = part.upright ? at.u : at.v;
        return place > part.from && place < part.to;
    });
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

void DrawView(const Sheet& sheet, const View& view, const ViewGeometry& geometry, SheetGraphics& out) {
    Painter paint(out, view.id);
    if (!geometry.error.empty()) {
        out.errors.push_back(geometry.error);
        paint.Text(geometry.error, view.at, kTextHeight, Align::Center);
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
    for (const auto line : {LineClass::Hidden, LineClass::Tangent, LineClass::Visible}) {
        if ((line == LineClass::Hidden && !view.hiddenLines) || (line == LineClass::Tangent && !view.tangentEdges)) {
            continue;
        }
        for (const auto& drawn : geometry.curves) {
            if (drawn.line == line) {
                const Pen pen = line == LineClass::Hidden    ? Pen::Hidden
                                : line == LineClass::Tangent ? Pen::Tangent
                                                             : Pen::Outline;
                for (const auto& piece : WithoutBreaks(view, drawn.curve)) {
                    paint.Draw(pen, OnSheet(view, piece));
                }
            }
        }
    }
    if (view.centerMarks && !view.pictorial) {
        constexpr double kPast = 2.5;
        for (const auto& mark : geometry.marks) {
            if ((mark.hidden && !view.hiddenLines) || IsLeftOut(view, mark.at)) {
                continue;
            }
            const Vec2 at = ToSheet(view, mark.at);
            const double reach = mark.radius * view.scale + kPast;
            paint.Line(Pen::Center, {at.u - reach, at.v}, {at.u + reach, at.v});
            paint.Line(Pen::Center, {at.u, at.v - reach}, {at.u, at.v + reach});
        }
        for (const auto& line : geometry.centerLines) {
            if (line.hidden && !view.hiddenLines) {
                continue;
            }
            const Vec2 from = ToSheet(view, line.from);
            const Vec2 to = ToSheet(view, line.to);
            const Vec2 past = Mul(Unit(Sub(to, from)), kPast);
            paint.Line(Pen::Center, Sub(from, past), Add(to, past));
        }
    }
    DrawBreakLines(paint, view, geometry);
    if (view.kind == ViewKind::Detail) {
        paint.Draw(Pen::Thin, Arc(ToSheet(view, view.detailCenter), view.detailRadius * view.scale, 0.0, 2.0 * kPi));
    }

    const bool otherScale = std::abs(view.scale - MainScale(sheet)) > 1.0e-9;
    std::string label;
    if (view.showLabel) {
        label = view.kind == ViewKind::Section ? view.name + "-" + view.name : view.name;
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
        const Vec2 center = ToSheet(parent, view.detailCenter);
        const double radius = view.detailRadius * parent.scale;
        paint.Draw(Pen::Thin, Arc(center, radius, 0.0, 2.0 * kPi));
        const Vec2 beside = Polar(center, radius + 1.5, kPi / 4.0);
        paint.Text(view.name, beside, 5.0);
        return;
    }
    if (view.kind != ViewKind::Section) {
        return;
    }
    const Vec2 from = ToSheet(parent, view.cutFrom);
    const Vec2 to = ToSheet(parent, view.cutTo);
    const Vec2 along = Unit(Sub(to, from));
    // The arrows show which way the viewer looks.
    const Vec2 look = Mul(view.direction, drawing.projection == Projection::ThirdAngle ? -1.0 : 1.0);
    constexpr double kEnd = 6.0;
    constexpr double kArrowLine = 8.0;
    paint.Line(Pen::Center, from, to);
    for (const auto& [end, inward] : {std::pair{from, along}, std::pair{to, Mul(along, -1.0)}}) {
        paint.Line(Pen::Cut, end, Add(end, Mul(inward, std::min(kEnd, 0.4 * Distance(from, to)))));
        const Vec2 tail = Sub(end, Mul(look, kArrowLine));
        paint.Line(Pen::Thin, tail, end);
        paint.Arrow(end, look, 4.0);
        const Vec2 letter = Sub(tail, Mul(look, 3.0));
        paint.Text(view.name, {letter.u, letter.v - 2.5}, 5.0, Align::Center);
    }
}

/// Text never stands on its head: it can be read from below or from the right.
double Readable(double angle) {
    while (angle > kPi / 2.0 + 1.0e-6) {
        angle -= kPi;
    }
    while (angle <= -kPi / 2.0 + 1.0e-6) {
        angle += kPi;
    }
    return angle;
}

/// Writes the text of a dimension with its middle at `at`. A tolerance with two values has them
/// above each other.
void DrawDimensionText(Painter& paint, const Dimension& dimension, double value, const Vec2& at, double angle) {
    const Vec2 along{std::cos(angle), std::sin(angle)};
    const Vec2 up = drawing::detail::Left(along);
    const bool stacked = dimension.tolerance == ToleranceKind::Deviation || dimension.tolerance == ToleranceKind::Limits;
    if (!stacked) {
        paint.Text(DimensionText(dimension, value), at, kTextHeight, Align::Center, angle);
        return;
    }
    const auto number = [&](double v, bool sign) {
        return (sign && v > 0.0 ? "+" : "") + NumberText(v, dimension.decimals);
    };
    const bool limits = dimension.tolerance == ToleranceKind::Limits;
    const std::string main = limits ? dimension.prefix : dimension.prefix + number(value, false) + dimension.suffix;
    const std::string high = number(limits ? value + dimension.upper : dimension.upper, !limits) + (limits ? dimension.suffix : "");
    const std::string low = number(limits ? value + dimension.lower : dimension.lower, !limits) + (limits ? dimension.suffix : "");
    const double small = limits ? 2.8 : 2.5;
    const double space = main.empty() ? 0.0 : 1.0;
    const double mainWidth = TextWidth(main, kTextHeight);
    const double width = mainWidth + space + std::max(TextWidth(high, small), TextWidth(low, small));
    const Vec2 left = Sub(at, Mul(along, 0.5 * width));
    paint.Text(main, left, kTextHeight, Align::Left, angle);
    const Vec2 column = Add(left, Mul(along, mainWidth + space));
    paint.Text(low, column, small, Align::Left, angle);
    paint.Text(high, Add(column, Mul(up, small + 0.8)), small, Align::Left, angle);
}

double DimensionTextWidth(const Dimension& dimension, double value) {
    return TextWidth(DimensionText(dimension, value), kTextHeight);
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
        if (length > kGap) {
            const Vec2 way = Unit(Sub(end, part));
            paint.Line(Pen::Thin, Add(part, Mul(way, kGap)), Add(end, Mul(way, kOvershoot)));
        }
    }
    const double length = Distance(low, high);
    const double width = DimensionTextWidth(dimension, value);
    const double place = Dot(Sub(text, low), along); // Of the text along the line
    const bool inside = place > 0.0 && place < length;
    const bool roomForArrows = length >= 2.0 * kArrow + (inside ? std::min(width, 4.0) : 1.0);
    double start = 0.0;
    double end = length;
    if (roomForArrows) {
        paint.Arrow(low, Mul(along, -1.0));
        paint.Arrow(high, along);
    } else {
        paint.Arrow(low, along);
        paint.Arrow(high, Mul(along, -1.0));
        start = -2.0 * kArrow;
        end = length + 2.0 * kArrow;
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

void DrawRound(Painter& paint, const Dimension& dimension, double value, const Vec2& center, double radius, const Vec2& text) {
    const Vec2 way = Distance(center, text) > 1.0e-6 ? Unit(Sub(text, center)) : Vec2{1.0, 0.0};
    const double width = DimensionTextWidth(dimension, value);
    const Vec2 rim = Add(center, Mul(way, radius));
    if (Distance(center, text) < radius) {
        const bool whole = dimension.kind == DimensionKind::Diameter;
        const Vec2 start = whole ? Sub(center, Mul(way, radius)) : center;
        paint.Line(Pen::Thin, start, rim);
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
    const Vec2 leader = Distance(shoulder, center) > radius ? Unit(Sub(shoulder, center)) : way;
    const Vec2 tip = Add(center, Mul(leader, radius));
    paint.Arrow(tip, Mul(leader, -1.0));
    paint.Line(Pen::Thin, tip, shoulder);
    paint.Line(Pen::Thin, shoulder, {text.u - side * 0.5 * width, text.v});
    DrawDimensionText(paint, dimension, value, {text.u, text.v + kTextLift}, 0.0);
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
            paint.Line(Pen::Thin, Add(meet, Mul(way, std::max(reach, 0.0) + kGap)), Add(meet, Mul(way, radius + kOvershoot)));
        } else if (radius < begin) {
            paint.Line(Pen::Thin, Add(meet, Mul(way, begin - kGap)), Add(meet, Mul(way, radius - kOvershoot)));
        }
    }
    const double first = towardText + before;
    const double last = towardText + after;
    paint.Draw(Pen::Thin, Arc(meet, radius, first, last - first));
    const double lean = 0.5 * kArrow / radius; // An arrow follows the arc, so it leans inward.
    paint.Arrow(Polar(meet, radius, first), {std::sin(first + lean), -std::cos(first + lean)});
    paint.Arrow(Polar(meet, radius, last), {-std::sin(last - lean), std::cos(last - lean)});
    DrawDimensionText(paint, dimension, value, {text.u, text.v + kTextLift}, 0.0);
}

void DrawDimension(const View& view, const ViewGeometry& geometry, const Dimension& dimension, SheetGraphics& out) {
    Painter paint(out, dimension.id);
    const Vec2 text = ToSheet(view, dimension.textAt);
    const auto value = Measure(geometry, dimension);
    if (!value) {
        out.lost.push_back(dimension.id);
        paint.Text(dimension.prefix + "?" + dimension.suffix, {text.u, text.v + kTextLift}, kTextHeight, Align::Center);
        for (const auto& anchor : dimension.anchors) {
            paint.Line(Pen::Thin, text, ToSheet(view, anchor.last));
        }
        return;
    }
    std::vector<AnchorPlace> places;
    for (const auto& anchor : dimension.anchors) {
        AnchorPlace place = *Locate(geometry, anchor);
        place.from = ToSheet(view, place.from);
        place.to = ToSheet(view, place.to);
        place.radius *= view.scale;
        places.push_back(place);
    }
    switch (dimension.kind) {
    case DimensionKind::Radius:
    case DimensionKind::Diameter:
        DrawRound(paint, dimension, *value, places[0].from, places[0].radius, text);
        break;
    case DimensionKind::Angle:
        DrawAngle(paint, dimension, *value, places[0], places[1], text);
        break;
    default:
        DrawLinear(paint, dimension, *value, places[0], places[1], text);
        break;
    }
}

void DrawNote(const Sheet& sheet, const Note& note, SheetGraphics& out) {
    Painter paint(out, note.id);
    std::istringstream lines(note.text);
    double width = 0.0;
    int row = 0;
    for (std::string line; std::getline(lines, line); ++row) {
        paint.Text(line, {note.at.u, note.at.v - row * note.height * 1.6}, note.height);
        width = std::max(width, TextWidth(line, note.height));
    }
    const View* view = FindView(sheet, note.view);
    if (!note.tip || !view) {
        return;
    }
    const double middle = note.at.v + 0.5 * note.height;
    paint.Leader(ToSheet(*view, *note.tip), {note.at.u - 1.5, middle}, {note.at.u + width + 1.5, middle});
}

/// The sign for the projection: a cone from the side and from its small end.
void DrawProjectionSign(Painter& paint, const Vec2& center, Projection projection) {
    constexpr double kLarge = 3.5;
    constexpr double kSmall = 1.75;
    constexpr double kHalfLength = 3.5;
    constexpr double kApart = 5.5;
    const double side = projection == Projection::ThirdAngle ? 1.0 : -1.0;
    const Vec2 circles{center.u - side * kApart, center.v};
    const Vec2 cone{center.u + side * kApart, center.v};
    paint.Draw(Pen::Outline, Arc(circles, kLarge, 0.0, 2.0 * kPi));
    paint.Draw(Pen::Outline, Arc(circles, kSmall, 0.0, 2.0 * kPi));
    const double left = cone.u - kHalfLength;
    const double right = cone.u + kHalfLength;
    paint.Line(Pen::Outline, {left, cone.v - kSmall}, {left, cone.v + kSmall});
    paint.Line(Pen::Outline, {right, cone.v - kLarge}, {right, cone.v + kLarge});
    paint.Line(Pen::Outline, {left, cone.v + kSmall}, {right, cone.v + kLarge});
    paint.Line(Pen::Outline, {left, cone.v - kSmall}, {right, cone.v - kLarge});
    paint.Line(Pen::Center, {center.u - 11.0, center.v}, {center.u + 11.0, center.v});
    paint.Line(Pen::Center, {circles.u, center.v - 5.0}, {circles.u, center.v + 5.0});
}

/// Shortens a text that does not fit, instead of letting it run over the next field.
std::string Fitted(const std::string& text, double height, double width, bool bold = false) {
    if (TextWidth(text, height, bold) <= width) {
        return text;
    }
    std::string out = text;
    while (!out.empty() && TextWidth(out + "...", height, bold) > width) {
        do { // Whole UTF-8 characters only
            const bool isTail = (static_cast<unsigned char>(out.back()) & 0xC0U) == 0x80U;
            out.pop_back();
            if (!isTail) {
                break;
            }
        } while (!out.empty());
    }
    return out + "...";
}

void DrawTitleBlock(const Drawing& drawing, std::size_t index, const DocumentInfo& info, SheetGraphics& out) {
    const Sheet& sheet = drawing.sheets[index];
    Painter paint(out, 0);
    paint.Box(Pen::Frame, {kFrameMargin, kFrameMargin}, {sheet.width - kFrameMargin, sheet.height - kFrameMargin});
    const auto [low, high] = TitleBlockArea(sheet);
    paint.Box(Pen::Frame, low, high);
    const double x1 = low.u + 40.0;
    const double x2 = low.u + 80.0;
    const double x3 = low.u + 130.0;
    const double y1 = low.v + 12.0;
    const double y2 = low.v + 26.0;
    paint.Line(Pen::Thin, {low.u, y1}, {high.u, y1});
    paint.Line(Pen::Thin, {low.u, y2}, {high.u, y2});
    paint.Line(Pen::Thin, {x1, low.v}, {x1, y2});
    paint.Line(Pen::Thin, {x2, low.v}, {x2, y1});
    paint.Line(Pen::Thin, {x3, low.v}, {x3, high.v});
    const auto field = [&](const char* caption, const std::string& value, double x, double top, double right,
                           double height, bool bold = false) {
        paint.Text(caption, {x + 1.5, top - 3.2}, 1.8);
        paint.Text(Fitted(value, height, right - x - 3.0, bold), {x + 1.5, top - 5.5 - height}, height, Align::Left, 0.0, bold);
    };
    const auto& block = drawing.titleBlock;
    field("TITLE", block.title.empty() ? info.title : block.title, low.u, high.v, x3, 5.0, true);
    field("DRAWING NO.", block.number.empty() ? info.title : block.number, x3, high.v, high.u, 3.5);
    field("DRAWN BY", block.author, low.u, y2, x1, 3.0);
    field("MATERIAL", info.material, x1, y2, x3, 3.0);
    field("DATE", block.date.empty() ? info.date : block.date, low.u, y1, x1, 3.0);
    field("SCALE", sheet.views.empty() ? std::string("-") : ScaleText(MainScale(sheet)), x1, y1, x2, 3.0);
    field("REVISION", block.revision.empty() ? LastRevision(drawing) : block.revision, x2, y1, x3, 3.0);
    field("SHEET", std::to_string(index + 1) + " / " + std::to_string(drawing.sheets.size()), x3, y1, high.u, 3.0);
    DrawProjectionSign(paint, {x3 + 14.0, 0.5 * (y1 + y2)}, drawing.projection);
    paint.Text("mm", {high.u - 4.0, 0.5 * (y1 + y2) - 0.5 * 3.0}, 3.0, Align::Right);
}

} // namespace

const PenStyle& StyleOf(Pen pen) {
    static const std::array<PenStyle, 7> kStyles{
        PenStyle{"VISIBLE", 0.5, {}},
        PenStyle{"TANGENT", 0.25, {}},
        PenStyle{"HIDDEN", 0.25, {3.0, 1.5}},
        PenStyle{"CENTER", 0.18, {8.0, 1.5, 1.0, 1.5}},
        PenStyle{"THIN", 0.18, {}},
        PenStyle{"CUT", 0.7, {}},
        PenStyle{"FRAME", 0.5, {}},
    };
    return kStyles[static_cast<std::size_t>(pen)];
}

double TextWidth(std::string_view text, double height, bool bold) {
    double units = 0.0;
    for (const char c : text) {
        const auto byte = static_cast<unsigned char>(c);
        if ((byte & 0xC0U) == 0x80U) {
            continue; // Continues the character before it
        }
        units += byte >= 32 && byte < 127 ? kWidths[byte - 32U] : 667;
    }
    return units / 1000.0 * FontSize(height) * (bold ? 1.08 : 1.0);
}

std::array<Vec2, 2> TitleBlockArea(const Sheet& sheet) {
    constexpr double kWidth = 180.0;
    const double right = sheet.width - kFrameMargin;
    return {Vec2{right - kWidth, kFrameMargin}, Vec2{right, kFrameMargin + kTitleBlockHeight}};
}

double MainScale(const Sheet& sheet) {
    return sheet.views.empty() ? 1.0 : sheet.views.front().scale;
}

SheetGraphics Compose(const Drawing& drawing, std::size_t index, const Model& model, const DocumentInfo& info) {
    SheetGraphics out;
    const Sheet& sheet = drawing.sheets.at(index);
    out.width = sheet.width;
    out.height = sheet.height;
    DrawTitleBlock(drawing, index, info, out);
    for (const auto& view : sheet.views) {
        DrawView(sheet, view, *model.Geometry(sheet, view), out);
    }
    for (const auto& view : sheet.views) {
        if (const View* parent = FindView(sheet, view.parent)) {
            DrawOrigin(drawing, *parent, view, out);
        }
    }
    for (const auto& dimension : sheet.dimensions) {
        if (const View* view = FindView(sheet, dimension.view)) {
            DrawDimension(*view, *model.Geometry(sheet, *view), dimension, out);
        }
    }
    for (const auto& note : sheet.notes) {
        DrawNote(sheet, note, out);
    }
    for (const auto& symbol : sheet.symbols) {
        if (const View* view = FindView(sheet, symbol.view)) {
            DrawSymbol(*view, symbol, info, out);
        }
    }
    for (const auto& table : sheet.tables) {
        const View* view = FindView(sheet, table.view);
        const auto geometry = view ? model.Geometry(sheet, *view) : nullptr;
        DrawTable(sheet, table, geometry.get(), info, out);
    }
    return out;
}

// --- Placing views without the user ---

namespace {

constexpr double kApart = 25.0; // Between views, with room for dimensions

struct Room {
    double width;
    double height;
};

/// The part of the sheet above the title block.
Room FreeRoom(const Sheet& sheet) {
    return {sheet.width - 2.0 * kFrameMargin, sheet.height - 2.0 * kFrameMargin - kTitleBlockHeight};
}

Vec2 SizeOf(const ViewGeometry& geometry) {
    return Sub(geometry.high, geometry.low);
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

double SuggestScale(const Sheet& sheet, const Model& model, const Frame& frame, bool withNeighbours) {
    Sheet scratch;
    View view;
    view.frame = frame;
    const Vec2 size = SizeOf(*model.Geometry(scratch, view));
    Room room = FreeRoom(sheet);
    double depth = 0.0;
    if (withNeighbours) {
        view.frame = {frame.right, Mul(TowardViewer(frame), -1.0)};
        depth = SizeOf(*model.Geometry(scratch, view)).v;
    }
    const double gaps = withNeighbours ? 3.0 : 2.0;
    room.width -= gaps * kApart;
    room.height -= gaps * kApart;
    const double scale = LargestScale(size.u + depth, size.v + depth, room);
    return scale > 0.0 ? scale : kScales.back();
}

Vec2 FreeCenter(const Sheet& sheet) {
    const Room room = FreeRoom(sheet);
    return {0.5 * sheet.width, kFrameMargin + kTitleBlockHeight + 0.5 * room.height};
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
    const auto& face = *model.Geometry(sheet, front);
    if (!face.error.empty()) {
        return Out::Failure(face.error);
    }
    if (front.scale <= 0.0) {
        front.scale = SuggestScale(sheet, model, front.frame, true);
    }
    const Vec2 size = SizeOf(face);
    View above;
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
    const double bottom = kFrameMargin + kTitleBlockHeight + gapV;
    const double faceLow = third ? bottom : bottom + depth * front.scale + gapV;
    front.at = {kFrameMargin + gapU - face.low.u * front.scale, faceLow - face.low.v * front.scale};
    const int parent = AddView(drawing, sheet, front);

    const auto add = [&](const Vec2& direction, double low, bool upright) {
        View view;
        view.kind = ViewKind::Projected;
        view.hiddenLines = front.hiddenLines;
        view.tangentEdges = front.tangentEdges;
        view.parent = parent;
        view.scaleOfParent = true;
        view.direction = direction;
        const int id = AddView(drawing, sheet, view);
        View& placed = *FindView(sheet, id);
        const auto& shown = *model.Geometry(sheet, placed);
        placed.at = upright ? Vec2{front.at.u, low - shown.low.v * placed.scale} : Vec2{low - shown.low.u * placed.scale, front.at.v};
    };
    const double sideLow = kFrameMargin + gapU + size.u * front.scale + gapU;
    const double otherLow = third ? faceLow + size.v * front.scale + gapV : bottom;
    add({0.0, third ? 1.0 : -1.0}, otherLow, true);
    add({1.0, 0.0}, sideLow, false);

    View corner;
    // The corner between the three straight views, whichever side of the model the first one shows.
    const Vec3 toward = Unit(Add(Add(TowardViewer(front.frame), front.frame.right), front.frame.up));
    corner.frame.right = Unit(Cross(front.frame.up, toward));
    corner.frame.up = Cross(toward, corner.frame.right);
    corner.pictorial = true;
    const auto& solid = *model.Geometry(sheet, corner);
    const Vec2 solidSize = SizeOf(solid);
    const Room cell{sheet.width - kFrameMargin - sideLow, depth * front.scale + gapV};
    corner.scale = std::min(front.scale, std::max(LargestScale(solidSize.u, solidSize.v, {cell.width - 10.0, cell.height - 10.0}),
                                                  kScales.back()));
    const Vec2 center{sideLow - 0.5 * gapU + 0.5 * (cell.width + 0.5 * gapU), otherLow + 0.5 * depth * front.scale};
    corner.at = Sub(center, Mul(solid.Center(), corner.scale));
    AddView(drawing, sheet, corner);
    return Out::Success(true);
}

} // namespace spark3d::drawing
