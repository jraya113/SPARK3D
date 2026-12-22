#include "spark3d/drawing/drawing_file.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>
#include <utility>

namespace spark3d::drawing {

namespace {

using nlohmann::json;

constexpr int kVersion = 3; // 2 added breaks, symbols and tables. 3 added own title blocks.

template <typename Enum>
struct NamedValue {
    Enum value;
    const char* name;
};

// These names are in saved files. Add new ones, but never change or reuse an existing one.
constexpr std::array kViewKinds{
    NamedValue<ViewKind>{ViewKind::Base, "base"}, NamedValue<ViewKind>{ViewKind::Projected, "projected"},
    NamedValue<ViewKind>{ViewKind::Auxiliary, "auxiliary"}, NamedValue<ViewKind>{ViewKind::Section, "section"},
    NamedValue<ViewKind>{ViewKind::Detail, "detail"}};
constexpr std::array kAnchorKinds{
    NamedValue<AnchorKind>{AnchorKind::Start, "start"}, NamedValue<AnchorKind>{AnchorKind::End, "end"},
    NamedValue<AnchorKind>{AnchorKind::Middle, "middle"}, NamedValue<AnchorKind>{AnchorKind::Center, "center"},
    NamedValue<AnchorKind>{AnchorKind::Low, "low"}, NamedValue<AnchorKind>{AnchorKind::High, "high"},
    NamedValue<AnchorKind>{AnchorKind::Whole, "whole"}};
constexpr std::array kDimensionKinds{
    NamedValue<DimensionKind>{DimensionKind::Horizontal, "horizontal"},
    NamedValue<DimensionKind>{DimensionKind::Vertical, "vertical"},
    NamedValue<DimensionKind>{DimensionKind::Aligned, "aligned"},
    NamedValue<DimensionKind>{DimensionKind::Radius, "radius"},
    NamedValue<DimensionKind>{DimensionKind::Diameter, "diameter"},
    NamedValue<DimensionKind>{DimensionKind::Angle, "angle"}};
constexpr std::array kToleranceKinds{
    NamedValue<ToleranceKind>{ToleranceKind::None, "none"},
    NamedValue<ToleranceKind>{ToleranceKind::Symmetric, "symmetric"},
    NamedValue<ToleranceKind>{ToleranceKind::Deviation, "deviation"},
    NamedValue<ToleranceKind>{ToleranceKind::Limits, "limits"}};
constexpr std::array kProjections{NamedValue<Projection>{Projection::ThirdAngle, "third"},
                                  NamedValue<Projection>{Projection::FirstAngle, "first"}};

constexpr std::array kSurfaceProcesses{
    NamedValue<SurfaceProcess>{SurfaceProcess::Any, "any"}, NamedValue<SurfaceProcess>{SurfaceProcess::Machined, "machined"},
    NamedValue<SurfaceProcess>{SurfaceProcess::NotMachined, "notMachined"}};
constexpr std::array kCharacteristics{
    NamedValue<Characteristic>{Characteristic::Straightness, "straightness"},
    NamedValue<Characteristic>{Characteristic::Flatness, "flatness"},
    NamedValue<Characteristic>{Characteristic::Roundness, "roundness"},
    NamedValue<Characteristic>{Characteristic::Cylindricity, "cylindricity"},
    NamedValue<Characteristic>{Characteristic::LineProfile, "lineProfile"},
    NamedValue<Characteristic>{Characteristic::SurfaceProfile, "surfaceProfile"},
    NamedValue<Characteristic>{Characteristic::Angularity, "angularity"},
    NamedValue<Characteristic>{Characteristic::Perpendicularity, "perpendicularity"},
    NamedValue<Characteristic>{Characteristic::Parallelism, "parallelism"},
    NamedValue<Characteristic>{Characteristic::Position, "position"},
    NamedValue<Characteristic>{Characteristic::Concentricity, "concentricity"},
    NamedValue<Characteristic>{Characteristic::Symmetry, "symmetry"},
    NamedValue<Characteristic>{Characteristic::Runout, "runout"},
    NamedValue<Characteristic>{Characteristic::TotalRunout, "totalRunout"}};
constexpr std::array kWeldKinds{
    NamedValue<WeldKind>{WeldKind::Fillet, "fillet"}, NamedValue<WeldKind>{WeldKind::Square, "square"},
    NamedValue<WeldKind>{WeldKind::V, "v"}, NamedValue<WeldKind>{WeldKind::Bevel, "bevel"},
    NamedValue<WeldKind>{WeldKind::U, "u"}, NamedValue<WeldKind>{WeldKind::J, "j"}};
constexpr std::array kWeldSides{NamedValue<WeldSide>{WeldSide::Arrow, "arrow"}, NamedValue<WeldSide>{WeldSide::Other, "other"},
                                NamedValue<WeldSide>{WeldSide::Both, "both"}};
constexpr std::array kTableKinds{NamedValue<TableKind>{TableKind::Parts, "parts"}, NamedValue<TableKind>{TableKind::Holes, "holes"},
                                 NamedValue<TableKind>{TableKind::Revisions, "revisions"}};

template <typename Table, typename Enum>
const char* NameOf(const Table& table, Enum value) {
    return std::find_if(table.begin(), table.end(), [&](const auto& entry) { return entry.value == value; })->name;
}

template <typename Table>
auto ValueOf(const Table& table, const json& j) {
    const auto name = j.get<std::string>();
    const auto it = std::find_if(table.begin(), table.end(), [&](const auto& entry) { return name == entry.name; });
    if (it == table.end()) {
        throw std::runtime_error("unknown name " + name);
    }
    return it->value;
}

json ToJson(const Vec2& p) { return json::array({p.u, p.v}); }
json ToJson(const Vec3& p) { return json::array({p.x, p.y, p.z}); }

/// JSON has no infinity, but 1e999 reads as one.
double Number(const json& j) {
    const double value = j.get<double>();
    if (!std::isfinite(value)) {
        throw std::runtime_error("a number is out of range");
    }
    return value;
}
double Positive(const json& j) {
    const double value = Number(j);
    if (!(value > 0.0)) {
        throw std::runtime_error("a size is not positive");
    }
    return value;
}
Vec2 Vec2From(const json& j) { return {Number(j.at(0)), Number(j.at(1))}; }
Vec3 Vec3From(const json& j) { return {Number(j.at(0)), Number(j.at(1)), Number(j.at(2))}; }

/// A list that files of version 1 do not have.
json ListIn(const json& j, const char* name) {
    const auto it = j.find(name);
    return it == j.end() ? json::array() : *it;
}

constexpr std::array kAligns{NamedValue<Align>{Align::Left, "left"}, NamedValue<Align>{Align::Center, "center"},
                             NamedValue<Align>{Align::Right, "right"}};

json ToJson(const OwnTitleBlock& block) {
    json strokes = json::array();
    for (const auto& stroke : block.strokes) {
        const auto& curve = stroke.curve;
        json s{{"thick", stroke.thick}};
        if (curve.kind == Curve::Kind::Arc) {
            s["center"] = ToJson(curve.center);
            s["radius"] = curve.radius;
            s["start"] = curve.start;
            s["sweep"] = curve.sweep;
        } else {
            s["from"] = ToJson(curve.points.front());
            s["to"] = ToJson(curve.points.back());
        }
        strokes.push_back(std::move(s));
    }
    json texts = json::array();
    for (const auto& text : block.texts) {
        texts.push_back({{"text", text.text}, {"at", ToJson(text.at)}, {"height", text.height}, {"angle", text.angle}, {"align", NameOf(kAligns, text.align)}});
    }
    return {{"width", block.width}, {"height", block.height}, {"strokes", strokes}, {"texts", texts}};
}

OwnTitleBlock BlockFrom(const json& j) {
    OwnTitleBlock block;
    block.width = Positive(j.at("width"));
    block.height = Positive(j.at("height"));
    for (const auto& s : j.at("strokes")) {
        const bool isArc = s.contains("center");
        const double sweep = isArc ? Positive(s.at("sweep")) : 0.0;
        if (sweep > 7.0) { // Radians. More than a full circle would take very many points.
            throw std::runtime_error("an arc is too long");
        }
        block.strokes.push_back({isArc ? Arc(Vec2From(s.at("center")), Positive(s.at("radius")), Number(s.at("start")), sweep)
                                       : Line(Vec2From(s.at("from")), Vec2From(s.at("to"))),
                                 s.at("thick").get<bool>()});
    }
    for (const auto& t : j.at("texts")) {
        block.texts.push_back({t.at("text").get<std::string>(), Vec2From(t.at("at")), Positive(t.at("height")), Number(t.at("angle")),
                               ValueOf(kAligns, t.at("align"))});
    }
    return block;
}

json ToJson(const View& v) {
    json breaks = json::array();
    for (const auto& part : v.breaks) {
        breaks.push_back({{"upright", part.upright}, {"from", part.from}, {"to", part.to}, {"ofParent", part.ofParent}});
    }
    return {{"breaks", breaks},
            {"id", v.id},
            {"kind", NameOf(kViewKinds, v.kind)},
            {"parent", v.parent},
            {"right", ToJson(v.frame.right)},
            {"up", ToJson(v.frame.up)},
            {"pictorial", v.pictorial},
            {"at", ToJson(v.at)},
            {"scale", v.scale},
            {"scaleOfParent", v.scaleOfParent},
            {"direction", ToJson(v.direction)},
            {"hiddenLines", v.hiddenLines},
            {"tangentEdges", v.tangentEdges},
            {"centerMarks", v.centerMarks},
            {"showLabel", v.showLabel},
            {"name", v.name},
            {"cutFrom", ToJson(v.cutFrom)},
            {"cutTo", ToJson(v.cutTo)},
            {"detailCenter", ToJson(v.detailCenter)},
            {"detailRadius", v.detailRadius}};
}

View ViewFrom(const json& j) {
    View v;
    v.id = j.at("id").get<int>();
    v.kind = ValueOf(kViewKinds, j.at("kind"));
    v.parent = j.at("parent").get<int>();
    v.frame = {Vec3From(j.at("right")), Vec3From(j.at("up"))};
    v.pictorial = j.at("pictorial").get<bool>();
    v.at = Vec2From(j.at("at"));
    v.scale = Positive(j.at("scale"));
    v.scaleOfParent = j.at("scaleOfParent").get<bool>();
    v.direction = Vec2From(j.at("direction"));
    v.hiddenLines = j.at("hiddenLines").get<bool>();
    v.tangentEdges = j.at("tangentEdges").get<bool>();
    v.centerMarks = j.at("centerMarks").get<bool>();
    v.showLabel = j.at("showLabel").get<bool>();
    v.name = j.at("name").get<std::string>();
    v.cutFrom = Vec2From(j.at("cutFrom"));
    v.cutTo = Vec2From(j.at("cutTo"));
    v.detailCenter = Vec2From(j.at("detailCenter"));
    v.detailRadius = Number(j.at("detailRadius"));
    for (const auto& part : ListIn(j, "breaks")) {
        v.breaks.push_back({part.at("upright").get<bool>(), Number(part.at("from")), Number(part.at("to")), part.at("ofParent").get<bool>()});
    }
    return v;
}

json ToJson(const Dimension& d) {
    json anchors = json::array();
    for (const auto& a : d.anchors) {
        anchors.push_back({{"body", a.body}, {"edge", a.edge}, {"kind", NameOf(kAnchorKinds, a.kind)}, {"last", ToJson(a.last)}});
    }
    return {{"id", d.id},
            {"view", d.view},
            {"kind", NameOf(kDimensionKinds, d.kind)},
            {"anchors", anchors},
            {"textAt", ToJson(d.textAt)},
            {"prefix", d.prefix},
            {"suffix", d.suffix},
            {"decimals", d.decimals},
            {"tolerance", NameOf(kToleranceKinds, d.tolerance)},
            {"upper", d.upper},
            {"lower", d.lower}};
}

Dimension DimensionFrom(const json& j) {
    Dimension d;
    d.id = j.at("id").get<int>();
    d.view = j.at("view").get<int>();
    d.kind = ValueOf(kDimensionKinds, j.at("kind"));
    for (const auto& a : j.at("anchors")) {
        d.anchors.push_back({a.at("body").get<std::string>(), a.at("edge").get<std::string>(),
                             ValueOf(kAnchorKinds, a.at("kind")), Vec2From(a.at("last"))});
    }
    d.textAt = Vec2From(j.at("textAt"));
    d.prefix = j.at("prefix").get<std::string>();
    d.suffix = j.at("suffix").get<std::string>();
    d.decimals = j.at("decimals").get<int>();
    d.tolerance = ValueOf(kToleranceKinds, j.at("tolerance"));
    d.upper = Number(j.at("upper"));
    d.lower = Number(j.at("lower"));
    return d;
}

json ToJson(const Note& n) {
    json j{{"id", n.id}, {"view", n.view}, {"at", ToJson(n.at)}, {"text", n.text}, {"height", n.height}};
    if (n.tip) {
        j["tip"] = ToJson(*n.tip);
    }
    return j;
}

Note NoteFrom(const json& j) {
    Note n;
    n.id = j.at("id").get<int>();
    n.view = j.at("view").get<int>();
    n.at = Vec2From(j.at("at"));
    n.text = j.at("text").get<std::string>();
    n.height = Positive(j.at("height"));
    if (const auto tip = j.find("tip"); tip != j.end()) {
        n.tip = Vec2From(*tip);
    }
    return n;
}

json ToJson(const Balloon& s) { return {{"kind", "balloon"}, {"body", s.body}}; }
json ToJson(const Datum& s) { return {{"kind", "datum"}, {"letter", s.letter}}; }
json ToJson(const SurfaceTexture& s) {
    return {{"kind", "surface"}, {"process", NameOf(kSurfaceProcesses, s.process)}, {"value", s.value}};
}
json ToJson(const GeometricTolerance& s) {
    return {{"kind", "tolerance"},
            {"characteristic", NameOf(kCharacteristics, s.characteristic)},
            {"diameter", s.diameter},
            {"value", s.value},
            {"datums", s.datums}};
}
json ToJson(const Weld& s) {
    return {{"kind", "weld"},
            {"weld", NameOf(kWeldKinds, s.kind)},
            {"side", NameOf(kWeldSides, s.side)},
            {"size", s.size},
            {"length", s.length},
            {"tail", s.tail},
            {"allAround", s.allAround},
            {"onSite", s.onSite}};
}

json ToJson(const Symbol& s) {
    return {{"id", s.id},
            {"view", s.view},
            {"tip", ToJson(s.tip)},
            {"at", ToJson(s.at)},
            {"sign", std::visit([](const auto& sign) { return ToJson(sign); }, s.sign)}};
}

Symbol SymbolFrom(const json& j) {
    Symbol s;
    s.id = j.at("id").get<int>();
    s.view = j.at("view").get<int>();
    s.tip = Vec2From(j.at("tip"));
    s.at = Vec2From(j.at("at"));
    const auto& sign = j.at("sign");
    const auto text = [&sign](const char* name) { return sign.at(name).get<std::string>(); };
    const auto kind = text("kind");
    if (kind == "balloon") {
        s.sign = Balloon{text("body")};
    } else if (kind == "datum") {
        s.sign = Datum{text("letter")};
    } else if (kind == "surface") {
        s.sign = SurfaceTexture{ValueOf(kSurfaceProcesses, sign.at("process")), text("value")};
    } else if (kind == "tolerance") {
        s.sign = GeometricTolerance{ValueOf(kCharacteristics, sign.at("characteristic")), sign.at("diameter").get<bool>(),
                                    text("value"), sign.at("datums").get<std::vector<std::string>>()};
    } else if (kind == "weld") {
        s.sign = Weld{ValueOf(kWeldKinds, sign.at("weld")), ValueOf(kWeldSides, sign.at("side")), text("size"), text("length"),
                      text("tail"), sign.at("allAround").get<bool>(), sign.at("onSite").get<bool>()};
    } else {
        throw std::runtime_error("unknown symbol " + kind);
    }
    return s;
}

json ToJson(const Table& t) {
    json revisions = json::array();
    for (const auto& revision : t.revisions) {
        revisions.push_back({{"name", revision.name}, {"description", revision.description}, {"date", revision.date}});
    }
    return {{"id", t.id}, {"kind", NameOf(kTableKinds, t.kind)}, {"at", ToJson(t.at)}, {"view", t.view}, {"origin", ToJson(t.origin)}, {"revisions", revisions}};
}

Table TableFrom(const json& j) {
    Table t;
    t.id = j.at("id").get<int>();
    t.kind = ValueOf(kTableKinds, j.at("kind"));
    t.at = Vec2From(j.at("at"));
    t.view = j.at("view").get<int>();
    t.origin = Vec2From(j.at("origin"));
    for (const auto& revision : j.at("revisions")) {
        t.revisions.push_back({revision.at("name").get<std::string>(), revision.at("description").get<std::string>(), revision.at("date").get<std::string>()});
    }
    return t;
}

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
    for (const auto& sheet : drawing.sheets) {
        take(sheet.id);
        std::set<int> views;
        for (const auto& view : sheet.views) {
            take(view.id);
            if ((view.kind == ViewKind::Base) != (view.parent == 0) || (view.parent != 0 && !views.contains(view.parent))) {
                throw std::runtime_error("a view has no parent");
            }
            views.insert(view.id);
        }
        for (const auto& dimension : sheet.dimensions) {
            take(dimension.id);
            const bool isRound = dimension.kind == DimensionKind::Radius || dimension.kind == DimensionKind::Diameter;
            if (!views.contains(dimension.view) || dimension.anchors.size() != (isRound ? 1U : 2U)) {
                throw std::runtime_error("a dimension is incomplete");
            }
        }
        for (const auto& note : sheet.notes) {
            take(note.id);
            if (note.view != 0 && !views.contains(note.view)) {
                throw std::runtime_error("a note has no view");
            }
        }
        for (const auto& symbol : sheet.symbols) {
            take(symbol.id);
            if (!views.contains(symbol.view)) {
                throw std::runtime_error("a symbol has no view");
            }
        }
        for (const auto& table : sheet.tables) {
            take(table.id);
            if (table.kind == TableKind::Holes ? !views.contains(table.view) : table.view != 0) {
                throw std::runtime_error("a table has no view");
            }
        }
    }
}

} // namespace

std::string Serialize(const Drawing& drawing) {
    json j;
    j["version"] = kVersion;
    j["nextId"] = drawing.nextId;
    j["projection"] = NameOf(kProjections, drawing.projection);
    const auto& block = drawing.titleBlock;
    j["titleBlock"] = {{"title", block.title},
                       {"number", block.number},
                       {"author", block.author},
                       {"revision", block.revision},
                       {"date", block.date},
                       {"more", block.more}};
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
        if (sheet.block) {
            s["block"] = ToJson(*sheet.block);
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
        if (j.at("version").get<int>() > kVersion) {
            return Out::Failure("The drawing was made by a newer version of SPARK3D");
        }
        Drawing drawing;
        drawing.nextId = j.at("nextId").get<int>();
        drawing.projection = ValueOf(kProjections, j.at("projection"));
        const auto& block = j.at("titleBlock");
        drawing.titleBlock = {block.at("title").get<std::string>(), block.at("number").get<std::string>(), block.at("author").get<std::string>(), block.at("revision").get<std::string>(), block.at("date").get<std::string>(), {}};
        if (const auto more = block.find("more"); more != block.end()) {
            drawing.titleBlock.more = more->get<std::map<std::string, std::string>>();
        }
        for (const auto& s : j.at("sheets")) {
            Sheet sheet;
            sheet.id = s.at("id").get<int>();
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
            if (const auto own = s.find("block"); own != s.end()) {
                sheet.block = std::make_shared<const OwnTitleBlock>(BlockFrom(*own));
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
