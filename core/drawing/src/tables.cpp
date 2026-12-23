#include "painter.hpp"

#include "spark3d/drawing/arrange.hpp"
#include "spark3d/drawing/dimensions.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <tuple>

namespace spark3d::drawing {

using namespace detail;

namespace {

constexpr double kRowHeight = 7.0;
constexpr double kHeaderText = 2.5;
constexpr double kCellText = 3.0;

/// Width of a column for this text. Fonts that stand in for Arial can be a little wider.
double ColumnWidth(const std::string& text, double height) {
    return 1.06 * TextWidth(text, height) + 3.0;
}

struct Cells {
    std::vector<std::string> header;
    std::vector<std::vector<std::string>> rows;
};

std::string SizeText(const Hole& hole, double unit, DimensionStandard standard) {
    const auto number = [&](double value) { return LengthNumber(value, unit, 2, standard); };
    if (standard == DimensionStandard::Asme) { // With the signs for a depth, a counterbore and a countersink
        std::string text = "Ø" + number(hole.diameter) + (hole.depth > 0.0 ? " \u21a7" + number(hole.depth) : " THRU");
        if (hole.boreDiameter > 0.0) {
            text += " \u2334Ø" + number(hole.boreDiameter) + " \u21a7" + number(hole.boreDepth);
        }
        if (hole.sinkDiameter > 0.0) {
            text += " \u2335Ø" + number(hole.sinkDiameter);
        }
        return text;
    }
    std::string text = "Ø" + number(hole.diameter) + (hole.depth > 0.0 ? " x " + number(hole.depth) + " DEEP" : " THRU");
    if (hole.boreDiameter > 0.0) {
        text += ", C'BORE Ø" + number(hole.boreDiameter) + " x " + number(hole.boreDepth);
    }
    if (hole.sinkDiameter > 0.0) {
        text += ", C'SINK Ø" + number(hole.sinkDiameter);
    }
    return text;
}

std::string WeldKindText(WeldKind kind) {
    switch (kind) {
    case WeldKind::Fillet: return "FILLET";
    case WeldKind::Square: return "SQUARE GROOVE";
    case WeldKind::V: return "V GROOVE";
    case WeldKind::Bevel: return "BEVEL GROOVE";
    case WeldKind::U: return "U GROOVE";
    case WeldKind::J: return "J GROOVE";
    case WeldKind::FlareV: return "FLARE V";
    case WeldKind::FlareBevel: return "FLARE BEVEL";
    case WeldKind::Plug: return "PLUG";
    case WeldKind::Spot: return "SPOT";
    case WeldKind::Seam: return "SEAM";
    case WeldKind::Back: return "BACK";
    case WeldKind::Surfacing: return "SURFACING";
    case WeldKind::Edge: return "EDGE";
    }
    return {};
}

/// Which way a table grows from its fixed corner.
Vec2 LowCorner(const Table& table, double width, double height) {
    switch (table.kind) {
    case TableKind::Parts:
        return {table.at.u - width, table.at.v};
    case TableKind::Revisions:
        return {table.at.u - width, table.at.v - height};
    case TableKind::Holes:
    case TableKind::Welds:
    case TableKind::Harness:
    case TableKind::HarnessWires:
    case TableKind::HarnessPins:
    case TableKind::Bends:
    case TableKind::Custom:
        break;
    }
    return {table.at.u, table.at.v - height};
}

/// Shows in the view where the holes are measured from.
void DrawTableOrigin(Painter& paint, const Vec2& at) {
    constexpr double kLength = 9.0;
    paint.Line(Pen::Thin, at, {at.u + kLength, at.v});
    paint.Line(Pen::Thin, at, {at.u, at.v + kLength});
    paint.Arrow({at.u + kLength, at.v}, {1.0, 0.0}, 2.5);
    paint.Arrow({at.u, at.v + kLength}, {0.0, 1.0}, 2.5);
    paint.Text("X", {at.u + kLength + 0.8, at.v - 1.25}, 2.5);
    paint.Text("Y", {at.u, at.v + kLength + 0.8}, 2.5, Align::Center);
}

} // namespace

void DrawCells(Painter& paint, const Table& table, const std::vector<std::string>& header, const std::vector<std::vector<std::string>>& rows, SheetGraphics& out) {
    std::vector<double> widths;
    for (std::size_t column = 0; column < header.size(); ++column) {
        double width = std::max(10.0, ColumnWidth(header[column], kHeaderText));
        for (const auto& row : rows) {
            width = std::max(width, ColumnWidth(row[column], kCellText));
        }
        widths.push_back(width);
    }
    double width = 0.0;
    for (const double each : widths) {
        width += each;
    }
    const double height = kRowHeight * static_cast<double>(rows.size() + 1);
    const Vec2 low = LowCorner(table, width, height);
    const Vec2 high{low.u + width, low.v + height};
    out.areas.push_back({table.id, low, high});
    paint.Box(Pen::Frame, low, high);
    for (std::size_t row = 0; row <= rows.size(); ++row) {
        const double top = high.v - kRowHeight * static_cast<double>(row);
        const double text = row == 0 ? kHeaderText : kCellText;
        if (row > 0) {
            paint.Line(row == 1 ? Pen::Frame : Pen::Thin, {low.u, top}, {high.u, top});
        }
        double u = low.u;
        for (std::size_t column = 0; column < widths.size(); ++column) {
            paint.Text(row == 0 ? header[column] : rows[row - 1][column], {u + 1.5, top - 0.5 * (kRowHeight + text)}, text);
            u += widths[column];
        }
    }
    double u = low.u;
    for (std::size_t column = 0; column + 1 < widths.size(); ++column) {
        u += widths[column];
        paint.Line(Pen::Thin, {u, low.v}, {u, high.v});
    }
}

Vec2 TablePlace(const Sheet& sheet, TableKind kind) {
    const auto [low, high] = TitleBlockArea(sheet);
    if (kind == TableKind::Welds || kind == TableKind::Bends || kind == TableKind::Custom || IsOfHarness(kind)) {
        return {kFrameMargin, sheet.height - kFrameMargin};
    }
    return kind == TableKind::Parts ? high : Vec2{high.u, sheet.height - kFrameMargin};
}

std::vector<HoleRow> HoleRows(const std::vector<Hole>& holes, const Vec2& origin, double unit, DimensionStandard standard) {
    // Small holes come first. Within a size, from left to right.
    std::vector<Hole> sorted = holes;
    const auto rounded = [](double value) { return std::llround(value * 1.0e3); };
    std::sort(sorted.begin(), sorted.end(), [&](const Hole& a, const Hole& b) {
        const auto key = [&](const Hole& h) {
            return std::tuple(rounded(h.diameter), rounded(h.depth), SizeText(h, 1.0, standard), rounded(h.at.u), rounded(h.at.v));
        };
        return key(a) < key(b);
    });
    std::vector<HoleRow> rows;
    std::string size;
    int letter = -1;
    int number = 0;
    for (const auto& hole : sorted) {
        const std::string text = SizeText(hole, 1.0, standard);
        if (rows.empty() || text != size) {
            size = text;
            ++letter;
            number = 0;
        }
        const std::string round = letter >= 26 ? std::string(1, static_cast<char>('A' + letter / 26 - 1)) : std::string();
        rows.push_back({round + static_cast<char>('A' + letter % 26) + std::to_string(++number), hole.at, Sub(hole.at, origin), SizeText(hole, unit, standard)});
    }
    return rows;
}

void DrawTable(const Sheet& sheet, const Table& table, const ViewGeometry* geometry, const DocumentInfo& info, const std::vector<ModelAnnotation>& annotations, SheetGraphics& out) {
    Painter paint(out, table.id);
    Cells cells;
    switch (table.kind) {
    case TableKind::Parts:
        cells.header = {"ITEM", "QTY", "PART NO.", "NAME", "MATERIAL"};
        for (std::size_t i = 0; i < info.parts.size(); ++i) {
            const auto& part = info.parts[i];
            cells.rows.push_back({ItemOf(info.parts, i), std::to_string(part.count > 0 ? part.count : static_cast<int>(part.bodies.size())), part.number, part.name, part.material});
        }
        break;
    case TableKind::Revisions:
        cells.header = {"REV", "DESCRIPTION", "DATE"};
        for (const auto& revision : table.revisions) {
            cells.rows.push_back({revision.name, revision.description, revision.date});
        }
        break;
    case TableKind::Welds: {
        cells.header = {"WELD", "TYPE", "SIZE", "LENGTH", "PROCESS", "WEIGHT"};
        double length = 0.0;
        double weight = 0.0;
        const auto grams = [](double value) { return value > 0.0 ? value < 1000.0 ? NumberText(value, 1) + " g" : NumberText(0.001 * value, 3) + " kg" : std::string("-"); };
        for (const auto& annotation : annotations) {
            const auto* sign = std::get_if<Sign>(&annotation.content);
            const auto* weld = sign ? std::get_if<Weld>(sign) : nullptr;
            if (!weld || !annotation.weld || annotation.weld->length <= 0.0) {
                continue;
            }
            std::string kinds;
            std::string sizes;
            for (const auto* side : {&weld->arrow, &weld->other}) {
                if (*side && !(side == &weld->other && weld->arrow == weld->other)) {
                    kinds += (kinds.empty() ? "" : " / ") + WeldKindText((*side)->kind);
                    sizes += (sizes.empty() ? "" : " / ") + (*side)->size;
                }
            }
            const double own = annotation.weld->volume * info.density * 1.0e-6;
            length += annotation.weld->length;
            weight += own;
            cells.rows.push_back({"W" + std::to_string(cells.rows.size() + 1), kinds + (weld->arrow && weld->arrow == weld->other ? ", BOTH SIDES" : ""), sizes,
                                  LengthNumber(annotation.weld->length, info.unit, 1, info.standard), weld->tail, grams(own)});
        }
        if (cells.rows.size() > 1) {
            cells.rows.push_back({"TOTAL", "", "", LengthNumber(length, info.unit, 1, info.standard), "", grams(weight)});
        }
        break;
    }
    case TableKind::Custom:
        cells.header = table.cells.front();
        cells.rows.assign(table.cells.begin() + 1, table.cells.end());
        break;
    case TableKind::Bends:
        cells.header = {"BEND", "DIRECTION", "ANGLE", "RADIUS", "K FACTOR", "ALLOWANCE"};
        for (const auto& bend : geometry ? geometry->bends : std::vector<FlatBend>{}) {
            cells.rows.push_back({"B" + std::to_string(cells.rows.size() + 1), bend.up ? "UP" : "DOWN", NumberText(bend.angle, 1) + "°",
                                  LengthNumber(bend.radius, info.unit, 2, info.standard), NumberText(bend.kFactor, 3), LengthNumber(bend.allowance, info.unit, 2, info.standard)});
        }
        break;
    case TableKind::Harness:
    case TableKind::HarnessWires:
    case TableKind::HarnessPins:
        DrawHarness(paint, table, info, out);
        return;
    case TableKind::Holes: {
        cells.header = {"HOLE", "X", "Y", "SIZE"};
        const View* view = FindView(sheet, table.view);
        if (!view || !geometry) {
            break;
        }
        DrawTableOrigin(paint, ToSheet(*view, table.origin));
        std::map<std::pair<long long, long long>, double> widest; // A counterbore needs more room for the letter.
        for (const auto& hole : geometry->holes) {
            widest[{std::llround(hole.at.u * 1.0e3), std::llround(hole.at.v * 1.0e3)}] = std::max({hole.diameter, hole.boreDiameter, hole.sinkDiameter});
        }
        for (const auto& row : HoleRows(geometry->holes, table.origin, info.unit, info.standard)) {
            cells.rows.push_back({row.tag, LengthNumber(row.distance.u, info.unit, 2, info.standard), LengthNumber(row.distance.v, info.unit, 2, info.standard), row.size});
            if (IsLeftOut(*view, row.at)) {
                continue; // The table still lists it.
            }
            const double radius = 0.5 * widest[{std::llround(row.at.u * 1.0e3), std::llround(row.at.v * 1.0e3)}] * view->scale;
            paint.Text(row.tag, Polar(ToSheet(*view, row.at), radius + 1.0, kPi / 4.0), kCellText);
        }
        break;
    }
    }
    DrawCells(paint, table, cells.header, cells.rows, out);
}

} // namespace spark3d::drawing
