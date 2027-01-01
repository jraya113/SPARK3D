#include "spark3d/drawing/sheet_graphics.hpp"

#include "glyphs.hpp"
#include "painter.hpp"
#include "sheet_parts.hpp"
#include "spark3d/drawing/arrange.hpp"
#include "spark3d/drawing/feature_notes.hpp"
#include "vec.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <utility>

namespace spark3d::drawing {

using namespace detail;

namespace {

/// Widths of the printable ASCII characters in Helvetica, in 1/1000 of the font size.
constexpr std::array<int, 95> kWidths{
    278, 278, 355, 556, 556, 889, 667, 191, 333, 333, 389, 584, 278, 333, 278, 278, 556, 556, 556,
    556, 556, 556, 556, 556, 556, 556, 278, 278, 584, 584, 584, 556, 1015, 667, 667, 722, 722, 667,
    611, 778, 722, 278, 500, 667, 556, 833, 722, 778, 667, 778, 722, 667, 611, 722, 667, 944, 667,
    667, 611, 278, 278, 278, 469, 556, 333, 556, 556, 500, 556, 556, 278, 556, 556, 222, 222, 500,
    222, 833, 556, 556, 556, 556, 333, 500, 278, 556, 500, 722, 500, 500, 500, 334, 260, 334, 584};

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
        info.weldDensities = std::move(it->second.weldDensities);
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

} // namespace spark3d::drawing
