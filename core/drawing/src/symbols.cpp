#include "spark3d/drawing/arrange.hpp"
#include "glyphs.hpp"
#include "painter.hpp"

#include <algorithm>
#include <cmath>
#include <regex>
#include <string>
#include <vector>

namespace spark3d::drawing {

using namespace detail;

namespace {

/// The sign of what a geometric tolerance limits, about 5 mm large.
void DrawCharacteristic(Painter& paint, Characteristic what, const Vec2& center) {
    constexpr double kHalf = 2.4;
    const auto at = [&](double u, double v) { return Vec2{center.u + kHalf * u, center.v + kHalf * v}; };
    const auto line = [&](double u1, double v1, double u2, double v2) { paint.Line(Pen::Thin, at(u1, v1), at(u2, v2)); };
    const auto circle = [&](double radius) { paint.Draw(Pen::Thin, Arc(center, kHalf * radius, 0.0, 2.0 * kPi)); };
    const auto arrow = [&](double u1, double v1, double u2, double v2) {
        line(u1, v1, u2, v2);
        paint.Arrow(at(u2, v2), Unit(Vec2{u2 - u1, v2 - v1}), 1.8);
    };
    switch (what) {
    case Characteristic::Straightness:
        line(-1, 0, 1, 0);
        break;
    case Characteristic::Flatness:
        line(-1, -0.5, 0.5, -0.5);
        line(0.5, -0.5, 1, 0.5);
        line(1, 0.5, -0.5, 0.5);
        line(-0.5, 0.5, -1, -0.5);
        break;
    case Characteristic::Roundness:
        circle(0.75);
        break;
    case Characteristic::Cylindricity:
        circle(0.5);
        line(-1, -0.8, -0.3, 0.8);
        line(0.3, -0.8, 1, 0.8);
        break;
    case Characteristic::SurfaceProfile:
        line(-0.9, -0.4, 0.9, -0.4);
        [[fallthrough]];
    case Characteristic::LineProfile:
        paint.Draw(Pen::Thin, Arc(at(0, -0.4), 0.9 * kHalf, 0.0, kPi));
        break;
    case Characteristic::Angularity:
        line(-1, -0.6, 1, -0.6);
        line(-1, -0.6, 0.8, 0.7);
        break;
    case Characteristic::Perpendicularity:
        line(0, 0.8, 0, -0.7);
        line(-0.9, -0.7, 0.9, -0.7);
        break;
    case Characteristic::Parallelism:
        line(-0.8, -0.8, 0, 0.8);
        line(0, -0.8, 0.8, 0.8);
        break;
    case Characteristic::Position:
        circle(0.6);
        line(-1, 0, 1, 0);
        line(0, -1, 0, 1);
        break;
    case Characteristic::Concentricity:
        circle(0.45);
        circle(0.9);
        break;
    case Characteristic::Symmetry:
        line(-1, 0, 1, 0);
        line(-0.6, 0.5, 0.6, 0.5);
        line(-0.6, -0.5, 0.6, -0.5);
        break;
    case Characteristic::Runout:
        arrow(-0.7, -0.8, 0.7, 0.8);
        break;
    case Characteristic::TotalRunout:
        line(-1, -0.8, 0, -0.8);
        arrow(-1, -0.8, 0.1, 0.8);
        arrow(0, -0.8, 1.1, 0.8);
        break;
    }
}

void Draw(Painter& paint, const Vec2& tip, const Vec2& at, const Datum& datum) {
    const double half = std::max(3.5, 0.5 * TextWidth(datum.letter, kTextHeight) + 1.5);
    const Vec2 way = Distance(at, tip) > 1.0e-6 ? Unit(Sub(at, tip)) : Vec2{0.0, 1.0};
    const Vec2 top = Add(tip, Mul(way, 3.0));
    paint.Shape({Add(tip, Mul(Left(way), 1.8)), Sub(tip, Mul(Left(way), 1.8)), top});
    // Up to the side of the box that faces the tip.
    const double toU = std::abs(way.u) > 1.0e-9 ? half / std::abs(way.u) : 1.0e9;
    const double toV = std::abs(way.v) > 1.0e-9 ? 3.5 / std::abs(way.v) : 1.0e9;
    const double inside = std::min(toU, toV);
    if (Distance(at, tip) > inside + 3.0) {
        paint.Line(Pen::Thin, top, Sub(at, Mul(way, inside)));
    }
    paint.Box(Pen::Thin, {at.u - half, at.v - 3.5}, {at.u + half, at.v + 3.5});
    paint.Text(datum.letter, {at.u, at.v - 0.5 * kTextHeight}, kTextHeight, Align::Center);
}

void Draw(Painter& paint, const Vec2& tip, const Vec2& at, const SurfaceTexture& texture) {
    constexpr double kLow = 5.0; // Heights of the two legs
    constexpr double kHigh = 10.5;
    const double lean = 1.0 / std::sqrt(3.0);
    const double textWidth = TextWidth(texture.value, kTextHeight);
    const double right = kHigh * lean + (texture.value.empty() ? 0.0 : textWidth + 2.0);
    // Close to the edge, the sign stands on it. Otherwise it stands on the end of an arrow.
    Vec2 foot = at;
    if (Distance(tip, at) < 4.0) {
        foot = tip;
    } else {
        const Vec2 start{at.u - kLow * lean - 1.0, at.v};
        const Vec2 end{at.u + right, at.v};
        paint.Line(Pen::Thin, start, end);
        paint.Leader(tip, start, end);
    }
    const auto place = [&](double u, double v) { return Vec2{foot.u + u, foot.v + v}; };
    paint.Line(Pen::Thin, foot, place(-kLow * lean, kLow));
    paint.Line(Pen::Thin, foot, place(kHigh * lean, kHigh));
    if (texture.process == SurfaceProcess::Machined) {
        paint.Line(Pen::Thin, place(-kLow * lean, kLow), place(kLow * lean, kLow));
    } else if (texture.process == SurfaceProcess::NotMachined) {
        paint.Draw(Pen::Thin, Arc(place(0.0, 2.0 * kLow / 3.0), kLow / 3.0, 0.0, 2.0 * kPi));
    }
    if (!texture.value.empty()) {
        paint.Line(Pen::Thin, place(kHigh * lean, kHigh), place(right, kHigh));
        paint.Text(texture.value, place(kHigh * lean + 1.0, kHigh - 1.2 - kTextHeight), kTextHeight);
    }
}

/// How the numbers in a sign are written.
struct NumberStyle {
    double unit = 1.0;
    DimensionStandard standard = DimensionStandard::Asme;
};

/// A feature control frame. `at` is the middle of the left side of its first row.
void Draw(Painter& paint, const Vec2& tip, const Vec2& at, const GeometricTolerance& tolerance, const NumberStyle& style) {
    constexpr double kHeight = 7.0;
    std::vector<ToleranceRow> rows{{tolerance.characteristic, tolerance.diameter, tolerance.value, tolerance.datums}};
    rows.insert(rows.end(), tolerance.more.begin(), tolerance.more.end());
    double right = at.u;
    for (std::size_t i = 0; i < rows.size();) {
        const std::size_t first = i;
        // The rows of a composite frame share one sign, and their values stand below each other.
        std::vector<std::vector<std::string>> cells;
        do {
            const auto& row = rows[i];
            cells.push_back({(row.diameter ? "Ø" : "") + WithSigns(ToleranceNumber(row.value, style.unit, style.standard))});
            for (const auto& datum : row.datums) {
                if (!datum.empty()) {
                    cells.back().push_back(WithSigns(datum));
                }
            }
        } while (++i < rows.size() && !rows[i].characteristic);
        const double top = at.v + kHeight * (0.5 - static_cast<double>(first));
        const double bottom = top - kHeight * static_cast<double>(i - first);
        paint.Box(Pen::Thin, {at.u, bottom}, {at.u + kHeight, top});
        DrawCharacteristic(paint, *rows[first].characteristic, {at.u + 0.5 * kHeight, 0.5 * (top + bottom)});
        double valueWidth = kHeight;
        for (const auto& row : cells) {
            valueWidth = std::max(valueWidth, TextWidth(row.front(), kTextHeight) + 3.0);
        }
        for (std::size_t r = 0; r < cells.size(); ++r) {
            const double middle = top - kHeight * (static_cast<double>(r) + 0.5);
            double u = at.u + kHeight;
            for (std::size_t c = 0; c < cells[r].size(); ++c) {
                const double width = c == 0 ? valueWidth : std::max(kHeight, TextWidth(cells[r][c], kTextHeight) + 3.0);
                paint.Box(Pen::Thin, {u, middle - 0.5 * kHeight}, {u + width, middle + 0.5 * kHeight});
                paint.Text(cells[r][c], {u + 0.5 * width, middle - 0.5 * kTextHeight}, kTextHeight, Align::Center);
                u += width;
            }
            if (first == 0 && r == 0) {
                right = u;
            }
        }
    }
    const Vec2 bend = paint.Leader(tip, at, {right, at.v});
    if (tolerance.reach != ToleranceReach::Feature) {
        paint.Draw(Pen::Thin, Arc(bend, 1.5, 0.0, 2.0 * kPi));
    }
    if (tolerance.reach == ToleranceReach::AllOver) {
        paint.Draw(Pen::Thin, Arc(bend, 2.5, 0.0, 2.0 * kPi));
    }
}

kernel::Vec2 At(double u, double v, const Vec2& foot, double side) {
    return Vec2{foot.u + u, foot.v + side * v};
}

void Line(double u1, double v1, double u2, double v2, Painter& paint, const Vec2& foot, double side) {
    paint.Line(Pen::Thin, At(u1, v1, foot, side), At(u2, v2, foot, side));
}

/// `start` is for the sign above the line. Below it, the arc is mirrored.
void DrawArc(double u, double v, double radius, double start, double sweep, Painter& paint, double side, const Vec2& foot) {
    paint.Draw(Pen::Thin, Arc(At(u, v, foot, side), radius, side > 0.0 ? start : -(start + sweep), sweep));
}

void DrawContour(const WeldSign& weld, double& top, Painter& paint, double side, const Vec2& foot) {
    switch (weld.contour) {
    case WeldContour::None:
        break;
    case WeldContour::Flush:
        Line(-2, top, 2, top, paint, foot, side);
        top += 0.8;
        break;
    case WeldContour::Convex:
        DrawArc(0, top - 2.0, 2.8, 0.25 * kPi, 0.5 * kPi, paint, side, foot);
        top += 1.6;
        break;
    case WeldContour::Concave:
        DrawArc(0, top + 2.8, 2.8, 1.25 * kPi, 0.5 * kPi, paint, side, foot);
        top += 1.6;
        break;
    }
}

/// The sign of a weld on its line, above it (`side` 1) or below it (-1).
void DrawWeldSign(Painter& paint, const WeldSign& weld, const Vec2& foot, double side) {
    // Texts stand upright on both sides, so they are placed by the edge that is nearer to the line.
    const auto text = [&](const std::string& what, double u, double v, double height) {
        paint.Text(what, {foot.u + u, foot.v + side * v - (side > 0.0 ? 0.0 : height)}, height, Align::Center);
    };
    constexpr double kSmall = 2.5;
    double rootAt = 2.0;
    double top = 4.0;
    switch (weld.kind) {
    case WeldKind::Fillet:
        Line(-2, 0, -2, 4, paint, foot, side);
        Line(-2, 4, 2, 0, paint, foot, side);
        break;
    case WeldKind::Square: {
        const double half = weld.root.empty() ? 0.9 : 0.5 * TextWidth(weld.root, 2.0) + 0.6;
        Line(-half, 0, -half, 4, paint, foot, side);
        Line(half, 0, half, 4, paint, foot, side);
        rootAt = 1.0;
        break;
    }
    case WeldKind::V:
        Line(-2.3, 4, 0, 0, paint, foot, side);
        Line(0, 0, 2.3, 4, paint, foot, side);
        break;
    case WeldKind::Bevel:
        Line(-1, 0, -1, 4, paint, foot, side);
        Line(-1, 0, 2, 4, paint, foot, side);
        break;
    case WeldKind::U:
        Line(0, 0, 0, 1.7, paint, foot, side);
        DrawArc(0, 3.7, 2.0, kPi, kPi, paint, side, foot);
        break;
    case WeldKind::J:
        Line(-1, 0, -1, 4, paint, foot, side);
        DrawArc(-1, 3.7, 2.0, 1.5 * kPi, 0.5 * kPi, paint, side, foot);
        break;
    case WeldKind::FlareV:
        DrawArc(-4.4, 0, 4.0, 0.0, 0.5 * kPi, paint, side, foot);
        DrawArc(4.4, 0, 4.0, 0.5 * kPi, 0.5 * kPi, paint, side, foot);
        break;
    case WeldKind::FlareBevel:
        Line(-1, 0, -1, 4, paint, foot, side);
        DrawArc(3.8, 0, 4.0, 0.5 * kPi, 0.5 * kPi, paint, side, foot);
        break;
    case WeldKind::Plug:
        Line(-2.5, 0, -2.5, 3, paint, foot, side);
        Line(-2.5, 3, 2.5, 3, paint, foot, side);
        Line(2.5, 3, 2.5, 0, paint, foot, side);
        rootAt = 0.5;
        top = 3.0;
        break;
    case WeldKind::Spot:
        DrawArc(0, 2, 2.0, 0.0, 2.0 * kPi, paint, side, foot);
        break;
    case WeldKind::Seam:
        DrawArc(0, 2, 2.0, 0.0, 2.0 * kPi, paint, side, foot);
        Line(-3.2, 1.4, 3.2, 1.4, paint, foot, side);
        Line(-3.2, 2.6, 3.2, 2.6, paint, foot, side);
        break;
    case WeldKind::Back:
        DrawArc(0, 0, 2.2, 0.0, kPi, paint, side, foot);
        top = 2.2;
        break;
    case WeldKind::Surfacing:
        DrawArc(-1.6, 0, 1.6, 0.0, kPi, paint, side, foot);
        DrawArc(1.6, 0, 1.6, 0.0, kPi, paint, side, foot);
        top = 1.6;
        break;
    case WeldKind::Edge:
        Line(-1.4, 0, -1.4, 4, paint, foot, side);
        Line(0, 0, 0, 4, paint, foot, side);
        Line(1.4, 0, 1.4, 4, paint, foot, side);
        break;
    }
    text(weld.root, 0.0, rootAt, 2.0);
    top += 0.8;
    if (!weld.angle.empty()) {
        text(weld.angle, 0.0, top, kSmall);
        top += kSmall + 0.8;
    }
    DrawContour(weld, top, paint, side, foot);
    text(weld.finish, 0.0, top, kSmall);
}

void Draw(Painter& paint, const Vec2& tip, const Vec2& at, const Weld& weld) {
    double sizeWidth = 0.0;
    double lengthWidth = 0.0;
    for (const auto* sign : {&weld.arrow, &weld.other}) {
        if (*sign) {
            sizeWidth = std::max(sizeWidth, TextWidth((*sign)->size, kTextHeight));
            lengthWidth = std::max(lengthWidth, TextWidth((*sign)->length, kTextHeight));
        }
    }
    const double before = 4.0 + sizeWidth + 3.0; // From the left end to the middle of the sign
    const double shift = weld.staggered && weld.arrow && weld.other ? 3.0 : 0.0;
    const double width = before + shift + 3.5 + lengthWidth + 4.0;
    // The line runs away from the arrow. The texts read from left to right either way.
    const double way = tip.u <= at.u ? 1.0 : -1.0;
    const double left = way > 0.0 ? at.u : at.u - width;
    const Vec2 end{at.u + way * width, at.v};
    paint.Line(Pen::Thin, at, end);
    paint.Line(Pen::Thin, tip, at);
    if (Distance(tip, at) > 1.0e-6) {
        paint.Arrow(tip, Unit(Sub(tip, at)));
    }
    // ISO: the arrow side stands on the solid line, and the other side hangs from a dashed line below
    // it. Equal welds on both sides need no dashed line.
    const bool iso = weld.standard == WeldStandard::Iso;
    const bool dashed = iso && !(weld.arrow && weld.other && *weld.arrow == *weld.other);
    constexpr double kDashedDown = 1.3;
    if (dashed) {
        paint.Line(Pen::Hidden, {left, at.v - kDashedDown}, {left + width, at.v - kDashedDown});
    }
    for (const bool arrowSide : {true, false}) {
        const auto& sign = arrowSide ? weld.arrow : weld.other;
        if (!sign) {
            continue;
        }
        const double side = arrowSide == iso ? 1.0 : -1.0;
        const double level = at.v - (dashed && side < 0.0 ? kDashedDown : 0.0);
        const double aside = side < 0.0 ? shift : 0.0;
        DrawWeldSign(paint, *sign, {left + before + aside, level}, side);
        const double base = level + (side > 0.0 ? 0.8 : -0.8 - kTextHeight);
        paint.Text(sign->size, {left + 4.0 + sizeWidth + aside, base}, kTextHeight, Align::Right);
        paint.Text(sign->length, {left + before + aside + 3.5, base}, kTextHeight);
    }
    if (weld.allAround) {
        paint.Draw(Pen::Thin, Arc(at, 1.5, 0.0, 2.0 * kPi));
    }
    if (weld.onSite) {
        paint.Line(Pen::Thin, at, {at.u, at.v + 9.0});
        paint.Shape({{at.u, at.v + 9.0}, {at.u, at.v + 5.5}, {at.u + way * 4.0, at.v + 7.25}});
    }
    if (!weld.tail.empty()) {
        paint.Line(Pen::Thin, end, {end.u + way * 3.0, end.v + 3.0});
        paint.Line(Pen::Thin, end, {end.u + way * 3.0, end.v - 3.0});
        paint.Text(weld.tail, {end.u + way * 4.0, end.v - 0.5 * kTextHeight}, kTextHeight, way > 0.0 ? Align::Left : Align::Right);
    }
}

} // namespace

WeldTail SplitTail(const std::string& tail) {
    static const std::regex kPlaces(R"((?:^|[\s,;(]+)(?:TYP(?:ICAL)?\.?\s*)?(\d{1,4})\s*(?:PLACES|PLCS?|PL)\b[.)]*)", std::regex::icase);
    std::smatch found;
    if (!std::regex_search(tail, found, kPlaces)) {
        return {tail, 1};
    }
    const int places = std::stoi(found[1].str());
    return places < 1 ? WeldTail{tail, 1} : WeldTail{found.prefix().str() + found.suffix().str(), places};
}

std::string JoinTail(const WeldTail& tail) {
    if (tail.places <= 1) {
        return tail.text;
    }
    return tail.text + (tail.text.empty() ? "" : " ") + "TYP " + std::to_string(tail.places) + " PLACES";
}

void DrawSign(Painter& paint, const Vec2& tip, const Vec2& at, const Sign& what, double unit, DimensionStandard standard) {
    std::visit([&](const auto& sign) {
        using Kind = std::decay_t<decltype(sign)>;
        if constexpr (std::is_same_v<Kind, GeometricTolerance>) {
            Draw(paint, tip, at, sign, {unit, standard});
        } else if constexpr (!std::is_same_v<Kind, Balloon> && !std::is_same_v<Kind, OwnSign>) {
            Draw(paint, tip, at, sign);
        }
    },
               what);
}

void DrawSymbol(const View& view, const Symbol& symbol, const DocumentInfo& info, SheetGraphics& out) {
    Painter paint(out, symbol.id, DimensionStyleOf(out.styles, 0));
    const Vec2 tip = ToSheet(view, symbol.tip);
    if (const auto* balloon = std::get_if<Balloon>(&symbol.sign)) {
        const auto part = std::find_if(info.parts.begin(), info.parts.end(), [&](const Part& each) {
            return std::find(each.bodies.begin(), each.bodies.end(), balloon->body) != each.bodies.end();
        });
        const bool isLost = part == info.parts.end();
        if (isLost) {
            out.lost.push_back(symbol.id);
        }
        const std::string number = isLost ? "?" : ItemOf(info.parts, static_cast<std::size_t>(part - info.parts.begin()));
        const std::string count = isLost ? std::string() : std::to_string(QuantityOf(*part));
        const double wide = std::max(TextWidth(number, kTextHeight), balloon->shape == BalloonShape::Split ? TextWidth(count, kTextHeight) : 0.0);
        const double radius = std::max(balloon->shape == BalloonShape::Split ? 6.0 : 5.0, 0.5 * wide + 2.0);
        const Vec2 at = symbol.at;
        const auto write = [&](const std::string& text, double above) { paint.Text(text, {at.u, at.v + above - 0.5 * kTextHeight}, kTextHeight, Align::Center); };
        const Vec2 to = Sub(tip, at);
        double leave = radius; // How far from the middle the line starts
        switch (balloon->shape) {
        case BalloonShape::Circle:
            paint.Draw(Pen::Thin, Arc(at, radius, 0.0, 2.0 * kPi));
            write(number, 0.0);
            break;
        case BalloonShape::Split:
            paint.Draw(Pen::Thin, Arc(at, radius, 0.0, 2.0 * kPi));
            paint.Line(Pen::Thin, {at.u - radius, at.v}, {at.u + radius, at.v});
            write(number, 0.5 * kTextHeight + 0.6);
            write(count, -0.5 * kTextHeight - 0.6);
            break;
        case BalloonShape::Hexagon: {
            for (int i = 0; i < 6; ++i) {
                paint.Line(Pen::Thin, Polar(at, radius, kPi / 3.0 * i), Polar(at, radius, kPi / 3.0 * (i + 1)));
            }
            const double turn = std::remainder(std::atan2(to.v, to.u) - kPi / 6.0, kPi / 3.0); // From the middle of a side
            leave = radius * std::cos(kPi / 6.0) / std::cos(turn);
            write(number, 0.0);
            break;
        }
        case BalloonShape::Square: {
            const double half = 0.9 * radius;
            paint.Box(Pen::Thin, {at.u - half, at.v - half}, {at.u + half, at.v + half});
            const double most = std::max(std::abs(to.u), std::abs(to.v));
            leave = most > 1.0e-9 ? half * Length(to) / most : half;
            write(number, 0.0);
            break;
        }
        case BalloonShape::Plain: {
            const double half = 0.5 * wide + 1.0;
            const double level = at.v - 0.5 * kTextHeight - 1.0;
            paint.Line(Pen::Thin, {at.u - half, level}, {at.u + half, level});
            write(number, 0.0);
            const Vec2 end{tip.u < at.u ? at.u - half : at.u + half, level};
            paint.Line(Pen::Thin, end, tip);
            paint.Arrow(tip, Unit(Sub(tip, end)));
            return;
        }
        }
        if (Distance(tip, at) > leave) {
            const Vec2 way = Unit(to);
            paint.Line(Pen::Thin, Add(at, Mul(way, leave)), tip);
            paint.Arrow(tip, way);
        }
        return;
    }
    DrawSign(paint, tip, symbol.at, symbol.sign, info.unit, info.standard);
}

} // namespace spark3d::drawing
