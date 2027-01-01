#include "painter.hpp"

#include "spark3d/drawing/arrange.hpp"
#include "spark3d/drawing/dimensions.hpp"
#include "spark3d/drawing/feature_notes.hpp"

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
    std::string text;
    for (const auto& part : HoleTexts(hole, unit, standard)) {
        text += (text.empty() ? "" : standard == DimensionStandard::Asme ? " " : ", ") + part;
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
Vec2 LowCorner(const Table& table, double width, double height, BlockCorner corner) {
    switch (table.kind) {
    case TableKind::Parts: // Away from the title block
        return {IsRight(corner) ? table.at.u - width : table.at.u, IsUpper(corner) ? table.at.v - height : table.at.v};
    case TableKind::Revisions:
        return {table.at.u - width, IsUpper(corner) ? table.at.v : table.at.v - height};
    case TableKind::Holes:
    case TableKind::Welds:
    case TableKind::Harness:
    case TableKind::HarnessWires:
    case TableKind::HarnessPins:
    case TableKind::Bends:
    case TableKind::Custom:
    case TableKind::Versions:
    case TableKind::Cuts:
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

const std::vector<TableColumn>& UsualColumns() {
    static const std::vector<TableColumn> kColumns{{"item"}, {"qty"}, {"number"}, {"name"}, {"material"}};
    return kColumns;
}

std::string TitleOf(const TableColumn& column) {
    if (!column.title.empty()) {
        return column.title;
    }
    static const std::map<std::string, std::string> kTitles{{"number", "PART NO."}, {"configuration", "SIZE"}, {"mass", "MASS"}, {"totalMass", "TOTAL MASS"}};
    if (const auto it = kTitles.find(column.key); it != kTitles.end()) {
        return it->second;
    }
    if (column.key.starts_with(kPropertyColumn)) {
        return column.key.substr(kPropertyColumn.size());
    }
    std::string title = column.key;
    std::transform(title.begin(), title.end(), title.begin(), [](char c) { return c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c; });
    return title;
}

void DrawCells(Painter& paint, const Table& table, const std::vector<std::string>& header, const std::vector<std::vector<std::string>>& rows, SheetGraphics& out, BlockCorner corner) {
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
    const Vec2 low = LowCorner(table, width, height, corner);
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
    if (kind == TableKind::Welds || kind == TableKind::Bends || kind == TableKind::Custom || kind == TableKind::Versions || kind == TableKind::Cuts || IsOfHarness(kind)) {
        return {kFrameMargin, sheet.corner == BlockCorner::UpperLeft ? low.v : sheet.height - kFrameMargin};
    }
    if (kind == TableKind::Parts) {
        return {IsRight(sheet.corner) ? high.u : low.u, IsUpper(sheet.corner) ? low.v : high.v};
    }
    return {sheet.width - kFrameMargin, IsUpper(sheet.corner) ? kFrameMargin : sheet.height - kFrameMargin};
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

namespace {

/// The rows of a list of welds
bool DrawWelds(Cells& cells, const std::vector<ModelAnnotation>& annotations, const DocumentInfo& info) {
    cells.header = {"WELD", "QTY", "TYPE", "SIZE", "LENGTH", "PROCESS", "WEIGHT"};
    double length = 0.0;
    double weight = 0.0;
    int welds = 0;
    const auto grams = [](double value) {
        return value > 0.0 ? value < 1000.0 ? NumberText(value, 1) + " g" : NumberText(0.001 * value, 3) + " kg"
                           : std::string("-");
    };
    for (const auto& annotation : annotations) {
        const auto* sign = std::get_if<Sign>(&annotation.content);
        const auto* weld = sign ? std::get_if<Weld>(sign) : nullptr;
        if (!weld || !annotation.weld || (annotation.weld->length <= 0.0 && annotation.weld->body.empty())) {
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
        const auto tail = SplitTail(weld->tail);
        const auto metal = info.weldDensities.find(annotation.weld->body);
        const double own = tail.places * annotation.weld->volume * (metal == info.weldDensities.end() ? info.density : metal->second) * 1.0e-6;
        length += tail.places * annotation.weld->length;
        welds += tail.places;
        weight += own;
        cells.rows.push_back({"W" + std::to_string(cells.rows.size() + 1), std::to_string(tail.places),
                              kinds + (weld->arrow && weld->arrow == weld->other ? ", BOTH SIDES" : ""), sizes,
                              LengthNumber(annotation.weld->length, info.unit, 1, info.standard), tail.text, grams(own)});
    }
    if (cells.rows.size() > 1) {
        cells.rows.push_back({"TOTAL", std::to_string(welds), "", "", LengthNumber(length, info.unit, 1, info.standard), "", grams(weight)});
    }
    return false;
    return true;
}

/// The rows of a cut list
bool DrawCuts(Cells& cells, const DocumentInfo& info) {
    cells.header = {"ITEM", "QTY", "NAME", "LENGTH", "END 1", "END 2", "MASS"};
    double length = 0.0;
    double mass = 0.0;
    const auto lengthText = [&](double value) { return value > 0.0 ? LengthNumber(value, info.unit, 1, info.standard) : std::string(); };
    const auto massText = [](double value) { return value > 0.0 ? NumberText(value, 3) + " kg" : std::string("-"); };
    for (const auto& cut : info.cuts) {
        const auto angle = [&](std::size_t end) { return cut.angles ? NumberText((*cut.angles)[end], 1) + "°" : std::string(); };
        length += cut.quantity * cut.length;
        mass += cut.quantity * cut.mass;
        cells.rows.push_back({std::to_string(cells.rows.size() + 1), std::to_string(cut.quantity), cut.name,
                              lengthText(cut.length), angle(0), angle(1), massText(cut.quantity * cut.mass)});
    }
    if (cells.rows.size() > 1) {
        cells.rows.push_back({"TOTAL", "", "", lengthText(length), "", "", massText(mass)});
    }
    return false;
    return true;
}

/// The rows of a table of holes
bool DrawHoles(Cells& cells, const Sheet& sheet, const Table& table, const ViewGeometry* geometry, Painter& paint, const DocumentInfo& info) {
    cells.header = {"HOLE", "X", "Y", "SIZE"};
    const View* view = FindView(sheet, table.view);
    if (!view || !geometry) {
        return false;
    }
    DrawTableOrigin(paint, ToSheet(*view, table.origin));
    std::map<std::pair<long long, long long>, double> widest; // A counterbore needs more room for the letter.
    for (const auto& hole : geometry->holes) {
        widest[{std::llround(hole.at.u * 1.0e3), std::llround(hole.at.v * 1.0e3)}] = std::max({hole.diameter, hole.boreDiameter, hole.sinkDiameter});
    }
    for (const auto& row : HoleRows(geometry->holes, table.origin, info.unit, info.standard)) {
        cells.rows.push_back({row.tag, LengthNumber(row.distance.u, info.unit, 2, info.standard),
                              LengthNumber(row.distance.v, info.unit, 2, info.standard), row.size});
        if (IsLeftOut(*view, row.at)) {
            continue; // The table still lists it.
        }
        const double radius = 0.5 * widest[{std::llround(row.at.u * 1.0e3), std::llround(row.at.v * 1.0e3)}] * view->scale;
        paint.Text(row.tag, Polar(ToSheet(*view, row.at), radius + 1.0, kPi / 4.0), kCellText);
    }
    return false;
    return true;
}

} // namespace

void DrawTable(const Sheet& sheet, const Table& table, const ViewGeometry* geometry, const DocumentInfo& info, const std::vector<ModelAnnotation>& annotations, SheetGraphics& out) {
    Painter paint(out, table.id);
    Cells cells;
    switch (table.kind) {
    case TableKind::Parts:
        for (const auto& column : table.columns.empty() ? UsualColumns() : table.columns) {
            cells.header.push_back(TitleOf(column));
        }
        for (std::size_t i = 0; i < info.parts.size(); ++i) {
            const auto& part = info.parts[i];
            auto& row = cells.rows.emplace_back();
            for (const auto& [key, title] : table.columns.empty() ? UsualColumns() : table.columns) {
                const auto value = part.values.find(key);
                row.push_back(key == "item"       ? ItemOf(info.parts, i)
                              : key == "qty"      ? std::to_string(QuantityOf(part))
                              : key == "number"   ? part.number
                              : key == "name"     ? part.name
                              : key == "material" ? part.material
                              : value == part.values.end() ? std::string()
                                                           : value->second);
            }
        }
        break;
    case TableKind::Versions:
        if (info.versions.empty()) {
            cells.header = {"SIZE"};
            break;
        }
        cells.header = info.versions.front();
        cells.rows.assign(info.versions.begin() + 1, info.versions.end());
        break;
    case TableKind::Revisions:
        cells.header = {"REV", "DESCRIPTION", "DATE"};
        for (const auto& revision : table.revisions) {
            cells.rows.push_back({revision.name, revision.description, revision.date});
        }
        break;
    case TableKind::Welds: {
        if (!DrawWelds(cells, annotations, info)) {
            break;
        }
    }
    case TableKind::Cuts: {
        if (!DrawCuts(cells, info)) {
            break;
        }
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
        if (!DrawHoles(cells, sheet, table, geometry, paint, info)) {
            break;
        }
    }
    }
    DrawCells(paint, table, cells.header, cells.rows, out, sheet.corner);
}

} // namespace spark3d::drawing
