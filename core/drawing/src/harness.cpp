#include "painter.hpp"

#include <algorithm>
#include <cmath>

namespace spark3d::drawing {

using namespace detail;

namespace {

constexpr double kPlugLength = 9.0; // Of the sign for a connector, in mm on the sheet
constexpr double kPlugWidth = 7.0;
constexpr double kSmall = 2.5;
constexpr double kGap = 6.0; // Between the parts of a harness on a sheet

const HarnessSheet* Find(const DocumentInfo& info, const std::string& id) {
    const auto it = std::find_if(info.harnesses.begin(), info.harnesses.end(), [&](const HarnessSheet& h) { return h.id == id; });
    return it == info.harnesses.end() ? nullptr : &*it;
}

/// Room on the sheet that the plugs and texts need around the cable, at each side.
Vec2 MarginOf(const HarnessSheet& harness) {
    double wide = 0.0;
    for (const auto& end : harness.ends) {
        wide = std::max({wide, TextWidth(end.name, kTextHeight, true), TextWidth(end.type, kSmall)});
    }
    return {kPlugLength + 1.06 * wide + 4.0, kPlugLength + 2.0 * kTextHeight + 5.0};
}

struct Extent {
    Vec2 low{};
    Vec2 high{};
};
Extent ExtentOf(const HarnessSheet& harness) {
    Extent extent;
    bool isFirst = true;
    for (const auto& run : harness.runs) {
        for (const auto& p : {run.from, run.to}) {
            extent.low = isFirst ? p : Vec2{std::min(extent.low.u, p.u), std::min(extent.low.v, p.v)};
            extent.high = isFirst ? p : Vec2{std::max(extent.high.u, p.u), std::max(extent.high.v, p.v)};
            isFirst = false;
        }
    }
    return extent;
}

void DrawEnd(Painter& paint, const HarnessSheet::End& end, const Vec2& at) {
    const Vec2 side = Mul(Left(end.out), 0.5 * kPlugWidth);
    const Vec2 front = Add(at, Mul(end.out, kPlugLength));
    if (end.type.empty()) { // Loose wires
        paint.Line(Pen::Outline, at, Add(front, side));
        paint.Line(Pen::Outline, at, front);
        paint.Line(Pen::Outline, at, Sub(front, side));
    } else {
        const std::vector<Vec2> corners{Add(at, side), Sub(at, side), Sub(front, side), Add(front, side)};
        for (std::size_t i = 0; i < corners.size(); ++i) {
            paint.Line(Pen::Outline, corners[i], corners[(i + 1) % corners.size()]);
        }
    }
    const double lines = end.type.empty() ? kTextHeight : kTextHeight + 1.5 + kSmall;
    Vec2 text = Add(front, Mul(end.out, 1.5)); // Base line of the name
    Align align = Align::Center;
    if (std::abs(end.out.u) > 0.5) {
        align = end.out.u > 0.0 ? Align::Left : Align::Right;
        text.v += 0.5 * lines - kTextHeight;
    } else {
        text.v += end.out.v > 0.0 ? lines - kTextHeight : -kTextHeight;
    }
    paint.Text(end.name, text, kTextHeight, align, 0.0, true);
    paint.Text(end.type, {text.u, text.v - 1.5 - kSmall}, kSmall, align);
}

void DrawBoard(Painter& paint, const Table& table, const HarnessSheet& harness, SheetGraphics& out) {
    const Vec2 margin = MarginOf(harness);
    const auto [low, high] = ExtentOf(harness);
    const auto place = [&, corner = Vec2{low.u, high.v}](const Vec2& p) {
        return Vec2{table.at.u + margin.u + (p.u - corner.u) * table.scale, table.at.v - margin.v + (p.v - corner.v) * table.scale};
    };
    out.areas.push_back({table.id, Sub(place({low.u, low.v}), margin), Add(place({high.u, high.v}), margin)});
    for (const auto& run : harness.runs) {
        const Vec2 from = place(run.from);
        const Vec2 to = place(run.to);
        paint.Line(Pen::Outline, from, to);
        Vec2 along = Unit(Sub(to, from));
        if (along.u < -1.0e-9 || (std::abs(along.u) <= 1.0e-9 && along.v < 0.0)) {
            along = Mul(along, -1.0); // Reads from below or from the right
        }
        const double angle = std::atan2(along.v, along.u);
        const Vec2 middle = Middle(from, to);
        paint.Text(NumberText(run.length, 0), Add(middle, Mul(Left(along), 1.2)), kTextHeight, Align::Center, angle);
        const std::string bundle = "Ø" + NumberText(run.diameter, 1) + ", " + std::to_string(run.wires) + (run.wires == 1 ? " WIRE" : " WIRES");
        if (TextWidth(bundle, kSmall) < Distance(from, to) - 2.0) {
            paint.Text(bundle, Sub(middle, Mul(Left(along), 1.2 + kSmall)), kSmall, Align::Center, angle);
        }
    }
    for (const auto& end : harness.ends) {
        DrawEnd(paint, end, place(end.at));
    }
}

} // namespace

void DrawHarness(Painter& paint, const Table& table, const DocumentInfo& info, SheetGraphics& out) {
    const HarnessSheet* harness = Find(info, table.source);
    const bool isBoard = table.kind == TableKind::Harness;
    if (!harness || (isBoard && !harness->problem.empty())) {
        const std::string text = harness ? harness->problem : "The cable of this drawing is gone";
        paint.Text(text, {table.at.u, table.at.v - kTextHeight}, kTextHeight);
        out.areas.push_back({table.id, {table.at.u, table.at.v - 2.0 * kTextHeight}, {table.at.u + TextWidth(text, kTextHeight), table.at.v}});
        out.lost.push_back(table.id);
        return;
    }
    if (isBoard) {
        DrawBoard(paint, table, *harness, out);
        return;
    }
    std::vector<std::vector<std::string>> rows;
    if (table.kind == TableKind::HarnessWires) {
        for (const auto& wire : harness->wires) {
            rows.push_back({wire.name, wire.from, wire.to, wire.size, wire.color, wire.signal, NumberText(wire.length, 0)});
        }
        DrawCells(paint, table, {"WIRE", "FROM", "TO", "SIZE", "COLOR", "SIGNAL", "LENGTH"}, rows, out);
        return;
    }
    std::string connector;
    for (const auto& pin : harness->pins) {
        rows.push_back({pin.connector == connector ? std::string() : pin.connector, pin.pin, pin.wires.empty() ? "-" : pin.wires, pin.signal});
        connector = pin.connector;
    }
    DrawCells(paint, table, {"CONN", "PIN", "WIRE", "SIGNAL"}, rows, out);
}

std::vector<int> PlaceHarness(Drawing& drawing, Sheet& sheet, const DocumentInfo& info, const std::string& source,
                              const std::vector<TableKind>& kinds, double scale) {
    const HarnessSheet* harness = Find(info, source);
    const auto wanted = [&](TableKind kind) { return std::find(kinds.begin(), kinds.end(), kind) != kinds.end(); };
    std::vector<int> added;
    if (!harness) {
        return added;
    }
    const auto add = [&](TableKind kind, const Vec2& at, double itsScale) {
        added.push_back(AddTable(drawing, sheet, {0, kind, at, 0, {}, {}, source, itsScale}));
        SheetGraphics graphics;
        Painter paint(graphics, added.back());
        DrawHarness(paint, sheet.tables.back(), info, graphics);
        return graphics.areas.back();
    };
    Vec2 at{kFrameMargin + kGap, sheet.height - kFrameMargin - kGap};
    if (wanted(TableKind::Harness)) {
        if (scale <= 0.0) {
            const auto [low, high] = ExtentOf(*harness);
            const Vec2 margin = MarginOf(*harness);
            const double wide = sheet.width - 2.0 * (kFrameMargin + kGap + margin.u);
            const double tall = (kinds.size() > 1 ? 0.45 : 0.7) * sheet.height - 2.0 * margin.v;
            scale = kScales.back();
            for (const double each : kScales) {
                if (each <= 1.0 && (high.u - low.u) * each <= wide && (high.v - low.v) * each <= std::max(tall, 1.0)) {
                    scale = each;
                    break;
                }
            }
        }
        at.v = add(TableKind::Harness, at, scale).low.v - kGap;
    }
    for (const auto kind : {TableKind::HarnessWires, TableKind::HarnessPins}) {
        if (wanted(kind)) {
            at.u = add(kind, at, 1.0).high.u + kGap;
        }
    }
    return added;
}

} // namespace spark3d::drawing
