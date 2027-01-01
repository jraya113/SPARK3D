#include "spark3d/drawing/drawing_file.hpp"

#include "drawing_json.hpp"
#include "spark3d/package/json_numbers.hpp"

#include <algorithm>
#include <array>
#include <map>
#include <nlohmann/json.hpp>
#include <set>
#include <stdexcept>
#include <utility>

namespace spark3d::drawing {

using namespace detail;
using nlohmann::json;

namespace {

// 2 added breaks, symbols and tables. 3 added own title blocks. 4 added both sides of a weld, exact
// and reference sizes, and the annotations of the model. 5 added cable harnesses, and parts that are
// drawn apart. 6 added ordinates, arc lengths, centers by hand, flat patterns, shading, sketches,
// pictures, custom tables and the standard of the dimensions. 8 added views of some of the bodies.
constexpr int kVersion = 9;

/// Version 7 would show all bodies and not say so, and version 8 would show bodies in place of a building. They still
/// read the drawings that need nothing newer.
int VersionFor(const Drawing& drawing) {
    int version = 7;
    for (const auto& sheet : drawing.sheets) {
        for (const auto& view : sheet.views) {
            version = std::max(version, view.building ? 9 : view.bodies.empty() ? 7 : 8);
        }
    }
    return version;
}

// These names are in saved files. Add new ones, but never change or reuse an existing one.
constexpr std::array kDimensionStandards{NamedValue<DimensionStandard>{DimensionStandard::Asme, "asme"},
                                          NamedValue<DimensionStandard>{DimensionStandard::Iso, "iso"}};

constexpr std::array kBlockCorners{NamedValue<BlockCorner>{BlockCorner::LowerRight, "lowerRight"},
                                   NamedValue<BlockCorner>{BlockCorner::LowerLeft, "lowerLeft"},
                                   NamedValue<BlockCorner>{BlockCorner::UpperRight, "upperRight"},
                                   NamedValue<BlockCorner>{BlockCorner::UpperLeft, "upperLeft"}};

constexpr std::array kProjections{NamedValue<Projection>{Projection::ThirdAngle, "third"},
                                  NamedValue<Projection>{Projection::FirstAngle, "first"}};

/// IDs must be different, and what depends on a view must come after it.
void Check(const Drawing& drawing) {
    std::set<int> ids;
    const auto take = [&](int id) {
        if (id <= 0 || id >= drawing.nextId || !ids.insert(id).second) {
            throw std::runtime_error("an ID is used twice");
        }
    };
    if (drawing.sheets.empty()) {
        throw std::runtime_error("there is no sheet");
    }
    for (const auto& symbol : drawing.symbols) {
        take(symbol.id);
    }
    for (const auto& sheet : drawing.sheets) {
        take(sheet.id);
        std::set<int> views;
        for (const auto& view : sheet.views) {
            take(view.id);
            if ((view.kind == ViewKind::Base || view.kind == ViewKind::Draft) != (view.parent == 0) || (view.parent != 0 && !views.contains(view.parent))) {
                throw std::runtime_error("a view has no parent");
            }
            if (view.building && view.kind != ViewKind::Base) {
                throw std::runtime_error("a view of a building has a parent");
            }
            views.insert(view.id);
        }
        for (const auto& dimension : sheet.dimensions) {
            take(dimension.id);
            if (!views.contains(dimension.view) || dimension.anchors.size() != (IsRound(dimension.kind) ? 1U : 2U)) {
                throw std::runtime_error("a dimension is incomplete");
            }
        }
        for (const auto& note : sheet.notes) {
            take(note.id);
            if ((note.view != 0 && !views.contains(note.view)) || (note.kind != NoteKind::Text && (note.view == 0 || note.anchors.empty()))) {
                throw std::runtime_error("a note has no view");
            }
        }
        for (const auto& symbol : sheet.symbols) {
            take(symbol.id);
            if (!views.contains(symbol.view) && !(symbol.view == 0 && std::holds_alternative<OwnSign>(symbol.sign))) {
                throw std::runtime_error("a symbol has no view");
            }
        }
        for (const auto& table : sheet.tables) {
            take(table.id);
            // Lists of parts and welds name a view when the drawing shows several files.
            const bool ofView = table.kind == TableKind::Holes || table.kind == TableKind::Bends;
            const bool ofFile = table.kind == TableKind::Parts || table.kind == TableKind::Welds || table.kind == TableKind::Versions || table.kind == TableKind::Cuts;
            if (ofView || (ofFile && table.view != 0) ? !views.contains(table.view) : table.view != 0) {
                throw std::runtime_error("a table has no view");
            }
        }
        for (const auto& center : sheet.centers) {
            take(center.id);
            if (!views.contains(center.view)) {
                throw std::runtime_error("a center line has no view");
            }
        }
        for (const auto& sketch : sheet.sketches) {
            take(sketch.id);
            if (sketch.view != 0 && !views.contains(sketch.view)) {
                throw std::runtime_error("a line on the sheet has no view");
            }
        }
        for (const auto& picture : sheet.pictures) {
            take(picture.id);
        }
        for (const auto& line : sheet.magnets) {
            take(line.id);
        }
    }
}

} // namespace

std::string SerializeSign(const Sign& sign) {
    return ToJson(sign).dump(-1, ' ', false, json::error_handler_t::replace);
}

kernel::Result<Sign> ParseSign(std::string_view text) {
    using Out = kernel::Result<Sign>;
    try {
        return Out::Success(SignFrom(json::parse(text)));
    } catch (const std::exception& ex) {
        return Out::Failure(std::string("The symbol is damaged: ") + ex.what());
    }
}

std::string Serialize(const Drawing& drawing) {
    json j;
    j["version"] = VersionFor(drawing);
    j["nextId"] = drawing.nextId;
    j["projection"] = NameOf(kProjections, drawing.projection);
    j["standard"] = NameOf(kDimensionStandards, drawing.standard);
    j["zones"] = drawing.zones;
    const auto& block = drawing.titleBlock;
    j["titleBlock"] = {{"title", block.title},
                       {"number", block.number},
                       {"author", block.author},
                       {"revision", block.revision},
                       {"date", block.date},
                       {"tolerances", block.tolerances},
                       {"more", block.more}};
    j["partOrder"] = drawing.partOrder;
    if (drawing.styles != Styles{}) {
        j["styles"] = ToJson(drawing.styles);
    }
    if (!drawing.sources.empty()) {
        j["sources"] = json::array();
        for (const auto& source : drawing.sources) {
            j["sources"].push_back({{"id", source.id}, {"file", source.file}});
        }
    }
    for (const auto& symbol : drawing.symbols) {
        j["symbols"].push_back({{"id", symbol.id}, {"name", symbol.name}, {"shape", ToJson(*symbol.shape)}});
    }
    j["sheets"] = json::array();
    for (const auto& sheet : drawing.sheets) {
        json s{{"id", sheet.id}, {"name", sheet.name}, {"width", sheet.width}, {"height", sheet.height}};
        s["views"] = json::array();
        s["dimensions"] = json::array();
        s["notes"] = json::array();
        for (const auto& view : sheet.views) {
            s["views"].push_back(ToJson(view));
        }
        for (const auto& dimension : sheet.dimensions) {
            s["dimensions"].push_back(ToJson(dimension));
        }
        for (const auto& note : sheet.notes) {
            s["notes"].push_back(ToJson(note));
        }
        s["symbols"] = json::array();
        for (const auto& symbol : sheet.symbols) {
            s["symbols"].push_back(ToJson(symbol));
        }
        s["tables"] = json::array();
        for (const auto& table : sheet.tables) {
            s["tables"].push_back(ToJson(table));
        }
        const auto keep = [&s](const char* name, const auto& items) {
            s[name] = json::array();
            for (const auto& item : items) {
                s[name].push_back(ToJson(item));
            }
        };
        keep("centers", sheet.centers);
        keep("sketches", sheet.sketches);
        keep("pictures", sheet.pictures);
        if (sheet.block) {
            s["block"] = ToJson(*sheet.block);
        }
        if (sheet.corner != BlockCorner::LowerRight) {
            s["corner"] = NameOf(kBlockCorners, sheet.corner);
        }
        if (!sheet.revision.empty()) {
            s["revision"] = sheet.revision;
        }
        if (!sheet.isCounted) {
            s["counted"] = false;
        }
        if (!sheet.isPrinted) {
            s["printed"] = false;
        }
        for (const auto& line : sheet.magnets) {
            s["magnets"].push_back({{"id", line.id}, {"from", ToJson(line.from)}, {"to", ToJson(line.to)}, {"even", line.isEven}, {"items", line.items}});
        }
        for (const auto& [item, layer] : sheet.layers) {
            s["layers"].push_back({item, layer});
        }
        j["sheets"].push_back(std::move(s));
    }
    // A text that is no valid UTF-8 must not stop the document from being saved.
    return j.dump(-1, ' ', false, json::error_handler_t::replace);
}

kernel::Result<Drawing> Parse(std::string_view text) {
    using Out = kernel::Result<Drawing>;
    const json j = json::parse(text, nullptr, false);
    if (!j.is_object()) {
        return Out::Failure("The drawing is damaged");
    }
    try {
        if (package::WholeNumber(j.at("version")) > kVersion) {
            return Out::Failure("The drawing was made by a newer version of Spark Designer");
        }
        Drawing drawing;
        drawing.nextId = package::WholeNumber(j.at("nextId"));
        drawing.projection = ValueOf(kProjections, j.at("projection"));
        // Drawings from before there was a choice keep their look.
        const auto standard = j.find("standard");
        drawing.standard = standard == j.end() ? DimensionStandard::Iso : ValueOf(kDimensionStandards, *standard);
        drawing.zones = j.value("zones", false);
        const auto& block = j.at("titleBlock");
        drawing.titleBlock = {block.at("title").get<std::string>(), block.at("number").get<std::string>(), block.at("author").get<std::string>(), block.at("revision").get<std::string>(), block.at("date").get<std::string>(), block.value("tolerances", std::string()), {}};
        if (const auto more = block.find("more"); more != block.end()) {
            drawing.titleBlock.more = more->get<std::map<std::string, std::string>>();
        }
        drawing.partOrder = ListIn(j, "partOrder").get<std::vector<std::string>>();
        if (const auto styles = j.find("styles"); styles != j.end()) {
            drawing.styles = StylesFrom(*styles);
        }
        for (const auto& symbol : ListIn(j, "symbols")) {
            drawing.symbols.push_back({package::WholeNumber(symbol.at("id")), symbol.at("name").get<std::string>(), std::make_shared<const OwnTitleBlock>(BlockFrom(symbol.at("shape")))});
        }
        for (const auto& source : ListIn(j, "sources")) {
            const int id = package::WholeNumber(source.at("id"));
            if (id < 0 || FindSource(drawing, id)) {
                return Out::Failure("The drawing is damaged");
            }
            drawing.sources.push_back({id, source.at("file").get<std::string>()});
        }
        for (const auto& s : j.at("sheets")) {
            Sheet sheet;
            sheet.id = package::WholeNumber(s.at("id"));
            sheet.name = s.at("name").get<std::string>();
            sheet.width = Positive(s.at("width"));
            sheet.height = Positive(s.at("height"));
            for (const auto& view : s.at("views")) {
                sheet.views.push_back(ViewFrom(view));
            }
            for (const auto& dimension : s.at("dimensions")) {
                sheet.dimensions.push_back(DimensionFrom(dimension));
            }
            for (const auto& note : s.at("notes")) {
                sheet.notes.push_back(NoteFrom(note));
            }
            for (const auto& symbol : ListIn(s, "symbols")) {
                sheet.symbols.push_back(SymbolFrom(symbol));
            }
            for (const auto& table : ListIn(s, "tables")) {
                sheet.tables.push_back(TableFrom(table));
            }
            for (const auto& center : ListIn(s, "centers")) {
                sheet.centers.push_back(CenterFrom(center));
            }
            for (const auto& sketch : ListIn(s, "sketches")) {
                sheet.sketches.push_back(SketchFrom(sketch));
            }
            for (const auto& picture : ListIn(s, "pictures")) {
                sheet.pictures.push_back(PictureFrom(picture));
            }
            if (const auto own = s.find("block"); own != s.end()) {
                sheet.block = std::make_shared<const OwnTitleBlock>(BlockFrom(*own));
            }
            if (const auto corner = s.find("corner"); corner != s.end()) {
                sheet.corner = ValueOf(kBlockCorners, *corner);
            }
            sheet.revision = s.value("revision", std::string());
            sheet.isCounted = s.value("counted", true);
            sheet.isPrinted = s.value("printed", true);
            for (const auto& line : ListIn(s, "magnets")) {
                sheet.magnets.push_back({package::WholeNumber(line.at("id")), Vec2From(line.at("from")), Vec2From(line.at("to")), line.at("even").get<bool>(), package::WholeNumbers(line.at("items"))});
            }
            for (const auto& pair : ListIn(s, "layers")) {
                sheet.layers[package::WholeNumber(pair.at(0))] = package::WholeNumber(pair.at(1));
            }
            drawing.sheets.push_back(std::move(sheet));
        }
        Check(drawing);
        return Out::Success(std::move(drawing));
    } catch (const std::exception& ex) {
        return Out::Failure(std::string("The drawing is damaged: ") + ex.what());
    }
}

} // namespace spark3d::drawing
