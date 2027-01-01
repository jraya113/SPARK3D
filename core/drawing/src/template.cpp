#include "spark3d/drawing/template.hpp"

#include "spark3d/drawing/drawing_file.hpp"
#include "spark3d/drawing/sheet_graphics.hpp"

#include "vec.hpp"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <system_error>
#include <utility>

namespace spark3d::drawing {

using namespace detail;

Drawing MakeTemplate(const Drawing& drawing, const Sheet& sheet) {
    Drawing out;
    out.projection = drawing.projection;
    out.standard = drawing.standard;
    out.zones = drawing.zones;
    out.styles = drawing.styles;
    for (const auto& symbol : drawing.symbols) {
        AddOwnSymbol(out, symbol.name, *symbol.shape);
    }
    out.titleBlock.tolerances = drawing.titleBlock.tolerances;
    Sheet empty;
    empty.id = out.nextId++;
    empty.name = "Sheet 1";
    empty.width = sheet.width;
    empty.height = sheet.height;
    empty.block = sheet.block;
    empty.corner = sheet.corner;
    for (const auto& note : sheet.notes) {
        if (note.view == 0) {
            AddNote(out, empty, note);
        }
    }
    for (Table table : sheet.tables) {
        if (table.kind != TableKind::Holes && table.kind != TableKind::Bends && table.kind != TableKind::Versions && !IsOfHarness(table.kind)) { // Those belong to one model.
            table.revisions.clear();
            table.view = 0;
            AddTable(out, empty, std::move(table));
        }
    }
    for (const auto& sketch : sheet.sketches) {
        if (sketch.view == 0 && sketch.kind != SketchKind::Cloud && sketch.kind != SketchKind::Tag) {
            AddSketch(out, empty, sketch);
        }
    }
    for (const auto& picture : sheet.pictures) { // Such as the logo of a company
        AddPicture(out, empty, picture);
    }
    out.sheets.push_back(std::move(empty));
    return out;
}

void SetProjection(Drawing& drawing, Projection projection, const CenterOf& centerOf) {
    const Projection before = drawing.projection;
    for (auto& sheet : drawing.sheets) { // Each one has to see the change.
        drawing.projection = before;
        ChangeInPlace(drawing, sheet, centerOf, [&]() { drawing.projection = projection; });
    }
}

void SetTitleBlock(Drawing& drawing, const std::shared_ptr<const OwnTitleBlock>& block) {
    for (auto& sheet : drawing.sheets) {
        const Vec2 before = TablePlace(sheet, TableKind::Parts);
        sheet.block = block;
        const Vec2 after = TablePlace(sheet, TableKind::Parts);
        for (auto& table : sheet.tables) {
            if (table.kind == TableKind::Parts && Distance(table.at, before) < 0.01) {
                table.at = after; // It goes on standing on the title block.
            }
        }
    }
}

void SetCorner(Sheet& sheet, BlockCorner corner) {
    if (sheet.corner == corner) {
        return;
    }
    std::vector<std::pair<TableKind, Vec2>> before;
    for (const auto& table : sheet.tables) {
        before.emplace_back(table.kind, TablePlace(sheet, table.kind));
    }
    sheet.corner = corner;
    for (std::size_t i = 0; i < sheet.tables.size(); ++i) {
        auto& table = sheet.tables[i];
        // These two may grow another way now, so where they were could be outside the frame.
        const bool turns = table.kind == TableKind::Parts || table.kind == TableKind::Revisions;
        if (turns || Distance(table.at, before[i].second) < 0.01) {
            table.at = TablePlace(sheet, table.kind);
        }
    }
}

namespace {

/// The styles and layers of a template take the place of those with the same name. Others stay, because something may use them.
/// Returns the new ID of each one.
std::map<int, int> TakeStyles(Drawing& drawing, const Styles& from) {
    auto& styles = drawing.styles;
    styles.pens = from.pens;
    styles.clearsTexts = from.clearsTexts;
    std::map<int, int> ids;
    const auto take = [&](auto& own, const auto& others) {
        for (const auto& other : others) {
            const auto same = std::find_if(own.begin(), own.end(), [&](const auto& each) { return each.name == other.name; });
            auto taken = other;
            taken.id = same == own.end() ? NextStyleId(styles) : same->id;
            ids[other.id] = taken.id;
            if (same == own.end()) {
                own.push_back(std::move(taken));
            } else {
                *same = std::move(taken);
            }
        }
    };
    take(styles.dimensions, from.dimensions);
    take(styles.texts, from.texts);
    take(styles.layers, from.layers);
    return ids;
}

} // namespace

void UseTemplate(Drawing& drawing, Sheet& sheet, const Drawing& from, const CenterOf& centerOf) {
    const Sheet& model = from.sheets.front();
    SetProjection(drawing, from.projection, centerOf);
    drawing.standard = from.standard;
    drawing.zones = from.zones;
    const auto ids = TakeStyles(drawing, from.styles);
    for (const auto& symbol : from.symbols) {
        if (std::none_of(drawing.symbols.begin(), drawing.symbols.end(), [&](const OwnSymbol& own) { return own.name == symbol.name; })) {
            AddOwnSymbol(drawing, symbol.name, *symbol.shape);
        }
    }
    if (!from.titleBlock.tolerances.empty()) {
        drawing.titleBlock.tolerances = from.titleBlock.tolerances;
    }
    ResizeSheet(sheet, model.width, model.height);
    SetCorner(sheet, model.corner);
    SetTitleBlock(drawing, model.block);
    for (const auto& note : model.notes) {
        const bool isThere = std::any_of(sheet.notes.begin(), sheet.notes.end(), [&](const Note& other) { return other.view == 0 && other.text == note.text; });
        if (note.view == 0 && !isThere) {
            Note taken = note;
            const auto style = ids.find(note.style);
            taken.style = style == ids.end() ? 0 : style->second;
            AddNote(drawing, sheet, std::move(taken));
        }
    }
    for (const auto& table : model.tables) {
        if (IsOfHarness(table.kind) || table.kind == TableKind::Bends) {
            continue;
        }
        const auto same = std::find_if(sheet.tables.begin(), sheet.tables.end(), [&](const Table& other) { return other.kind == table.kind && other.cells == table.cells; });
        if (same != sheet.tables.end() && table.kind != TableKind::Holes) {
            same->at = table.at;
        } else if (table.kind != TableKind::Holes) {
            AddTable(drawing, sheet, table);
        }
    }
    const auto close = [](const Vec2& a, const Vec2& b) { return Distance(a, b) < 0.01; };
    for (const auto& sketch : model.sketches) {
        const bool isThere = std::any_of(sheet.sketches.begin(), sheet.sketches.end(), [&](const SheetSketch& other) {
            return other.view == 0 && other.kind == sketch.kind && std::equal(other.points.begin(), other.points.end(), sketch.points.begin(), sketch.points.end(), close);
        });
        if (!isThere) {
            AddSketch(drawing, sheet, sketch);
        }
    }
    for (const auto& picture : model.pictures) {
        const bool isThere = std::any_of(sheet.pictures.begin(), sheet.pictures.end(), [&](const SheetPicture& other) { return *other.data == *picture.data; });
        if (!isThere) {
            AddPicture(drawing, sheet, picture);
        }
    }
}

kernel::Result<bool> WriteTemplate(const Drawing& from, const std::filesystem::path& path) {
    using Out = kernel::Result<bool>;
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file << Serialize(from);
    file.close();
    if (!file) {
        std::error_code ignored;
        std::filesystem::remove(path, ignored);
        return Out::Failure("The template could not be written");
    }
    return Out::Success(true);
}

kernel::Result<Drawing> ReadTemplate(const std::filesystem::path& path) {
    using Out = kernel::Result<Drawing>;
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        return Out::Failure("The template could not be opened");
    }
    const std::string text{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    auto read = Parse(text);
    if (!read) {
        return Out::Failure("This is no template that Spark Designer can read. " + read.error);
    }
    // Whatever else is in the file does not belong in a template.
    return Out::Success(MakeTemplate(read.value, read.value.sheets.front()));
}

} // namespace spark3d::drawing
