// Dimensions, notes, symbols, tables, center lines, sketches and pictures in the file of a drawing.
#include "spark3d/drawing/drawing_file.hpp"

#include "drawing_json.hpp"
#include "spark3d/package/json_numbers.hpp"

#include <algorithm>
#include <array>
#include <nlohmann/json.hpp>
#include <stdexcept>

namespace spark3d::drawing {

using nlohmann::json;

namespace detail {

namespace {

// These names are in saved files. Add new ones, but never change or reuse an existing one.
constexpr std::array kAnchorKinds{
    NamedValue<AnchorKind>{AnchorKind::Start, "start"}, NamedValue<AnchorKind>{AnchorKind::End, "end"},
    NamedValue<AnchorKind>{AnchorKind::Middle, "middle"}, NamedValue<AnchorKind>{AnchorKind::Center, "center"},
    NamedValue<AnchorKind>{AnchorKind::Low, "low"}, NamedValue<AnchorKind>{AnchorKind::High, "high"},
    NamedValue<AnchorKind>{AnchorKind::Whole, "whole"}, NamedValue<AnchorKind>{AnchorKind::Nearest, "nearest"},
    NamedValue<AnchorKind>{AnchorKind::Farthest, "farthest"}};

constexpr std::array kDimensionKinds{
    NamedValue<DimensionKind>{DimensionKind::Horizontal, "horizontal"},
    NamedValue<DimensionKind>{DimensionKind::Vertical, "vertical"},
    NamedValue<DimensionKind>{DimensionKind::Aligned, "aligned"},
    NamedValue<DimensionKind>{DimensionKind::Radius, "radius"},
    NamedValue<DimensionKind>{DimensionKind::Diameter, "diameter"},
    NamedValue<DimensionKind>{DimensionKind::Angle, "angle"},
    NamedValue<DimensionKind>{DimensionKind::ArcLength, "arcLength"},
    NamedValue<DimensionKind>{DimensionKind::OrdinateX, "ordinateX"},
    NamedValue<DimensionKind>{DimensionKind::OrdinateY, "ordinateY"}};

constexpr std::array kCenterKinds{
    NamedValue<CenterKind>{CenterKind::Mark, "mark"}, NamedValue<CenterKind>{CenterKind::Line, "line"},
    NamedValue<CenterKind>{CenterKind::Pattern, "pattern"}};

constexpr std::array kSketchKinds{
    NamedValue<SketchKind>{SketchKind::Line, "line"}, NamedValue<SketchKind>{SketchKind::Rectangle, "rectangle"},
    NamedValue<SketchKind>{SketchKind::Circle, "circle"}, NamedValue<SketchKind>{SketchKind::Arc, "arc"},
    NamedValue<SketchKind>{SketchKind::Cloud, "cloud"}, NamedValue<SketchKind>{SketchKind::Tag, "tag"}};

constexpr std::array kSketchStyles{
    NamedValue<SketchStyle>{SketchStyle::Thin, "thin"}, NamedValue<SketchStyle>{SketchStyle::Thick, "thick"},
    NamedValue<SketchStyle>{SketchStyle::Dashed, "dashed"}, NamedValue<SketchStyle>{SketchStyle::Center, "center"}};

constexpr std::array kToleranceKinds{
    NamedValue<ToleranceKind>{ToleranceKind::None, "none"},
    NamedValue<ToleranceKind>{ToleranceKind::Symmetric, "symmetric"},
    NamedValue<ToleranceKind>{ToleranceKind::Deviation, "deviation"},
    NamedValue<ToleranceKind>{ToleranceKind::Limits, "limits"}};

constexpr std::array kTableKinds{NamedValue<TableKind>{TableKind::Parts, "parts"}, NamedValue<TableKind>{TableKind::Holes, "holes"},
                                 NamedValue<TableKind>{TableKind::Revisions, "revisions"},
                                 NamedValue<TableKind>{TableKind::Welds, "welds"},
                                 NamedValue<TableKind>{TableKind::Harness, "harness"},
                                 NamedValue<TableKind>{TableKind::HarnessWires, "harnessWires"},
                                 NamedValue<TableKind>{TableKind::HarnessPins, "harnessPins"},
                                 NamedValue<TableKind>{TableKind::Bends, "bends"},
                                 NamedValue<TableKind>{TableKind::Custom, "custom"},
                                 NamedValue<TableKind>{TableKind::Versions, "versions"},
                                 NamedValue<TableKind>{TableKind::Cuts, "cuts"}};

constexpr std::array kNoteKinds{NamedValue<NoteKind>{NoteKind::Hole, "hole"}, NamedValue<NoteKind>{NoteKind::Chamfer, "chamfer"},
                                NamedValue<NoteKind>{NoteKind::Bend, "bend"}, NamedValue<NoteKind>{NoteKind::Punch, "punch"}};

} // namespace

json ToJson(const std::vector<Anchor>& all) {
    json anchors = json::array();
    for (const auto& a : all) {
        anchors.push_back({{"body", a.body}, {"edge", a.edge}, {"kind", NameOf(kAnchorKinds, a.kind)}, {"last", ToJson(a.last)}});
    }
    return anchors;
}

std::vector<Anchor> AnchorsFrom(const json& j) {
    std::vector<Anchor> anchors;
    for (const auto& a : j) {
        anchors.push_back({a.at("body").get<std::string>(), a.at("edge").get<std::string>(),
                           ValueOf(kAnchorKinds, a.at("kind")), Vec2From(a.at("last"))});
    }
    return anchors;
}

json ToJson(const Dimension& d) {
    json j{{"id", d.id},
            {"view", d.view},
            {"kind", NameOf(kDimensionKinds, d.kind)},
            {"anchors", ToJson(d.anchors)},
            {"textAt", ToJson(d.textAt)},
            {"prefix", d.prefix},
            {"suffix", d.suffix},
            {"decimals", d.decimals},
            {"tolerance", NameOf(kToleranceKinds, d.tolerance)},
            {"upper", d.upper},
            {"lower", d.lower},
            {"basic", d.basic},
            {"reference", d.reference},
            {"jog", d.jog},
            {"clear", d.clear}};
    if (d.style != 0) {
        j["style"] = d.style;
    }
    return j;
}

Dimension DimensionFrom(const json& j) {
    Dimension d;
    d.id = package::WholeNumber(j.at("id"));
    d.view = package::WholeNumber(j.at("view"));
    d.kind = ValueOf(kDimensionKinds, j.at("kind"));
    d.anchors = AnchorsFrom(j.at("anchors"));
    d.textAt = Vec2From(j.at("textAt"));
    d.prefix = j.at("prefix").get<std::string>();
    d.suffix = j.at("suffix").get<std::string>();
    d.decimals = package::WholeNumber(j.at("decimals"));
    d.tolerance = ValueOf(kToleranceKinds, j.at("tolerance"));
    d.upper = Number(j.at("upper"));
    d.lower = Number(j.at("lower"));
    d.basic = Switch(j, "basic");
    d.reference = Switch(j, "reference");
    d.jog = Switch(j, "jog");
    d.clear = Switch(j, "clear");
    d.style = package::WholeNumber(j, "style", 0);
    return d;
}

json ToJson(const Note& n) {
    json j{{"id", n.id}, {"view", n.view}, {"at", ToJson(n.at)}, {"text", n.text}, {"height", n.height}};
    if (n.tip) {
        j["tip"] = ToJson(*n.tip);
    }
    if (n.kind != NoteKind::Text) {
        j["kind"] = NameOf(kNoteKinds, n.kind);
        j["anchors"] = ToJson(n.anchors);
    }
    if (n.style != 0) {
        j["style"] = n.style;
    }
    return j;
}

Note NoteFrom(const json& j) {
    Note n;
    n.id = package::WholeNumber(j.at("id"));
    n.view = package::WholeNumber(j.at("view"));
    n.at = Vec2From(j.at("at"));
    n.text = j.at("text").get<std::string>();
    n.height = NotNegative(j.at("height"));
    n.style = package::WholeNumber(j, "style", 0);
    if (const auto tip = j.find("tip"); tip != j.end()) {
        n.tip = Vec2From(*tip);
    }
    if (const auto kind = j.find("kind"); kind != j.end()) {
        n.kind = ValueOf(kNoteKinds, *kind);
        n.anchors = AnchorsFrom(j.at("anchors"));
    }
    return n;
}

json ToJson(const Symbol& s) {
    return {{"id", s.id},
            {"view", s.view},
            {"tip", ToJson(s.tip)},
            {"at", ToJson(s.at)},
            {"sign", ToJson(s.sign)}};
}

Symbol SymbolFrom(const json& j) {
    Symbol s;
    s.id = package::WholeNumber(j.at("id"));
    s.view = package::WholeNumber(j.at("view"));
    s.tip = Vec2From(j.at("tip"));
    s.at = Vec2From(j.at("at"));
    s.sign = SignFrom(j.at("sign"));
    return s;
}

json ToJson(const Table& t) {
    json revisions = json::array();
    for (const auto& revision : t.revisions) {
        revisions.push_back({{"name", revision.name}, {"description", revision.description}, {"date", revision.date}});
    }
    json j{{"id", t.id}, {"kind", NameOf(kTableKinds, t.kind)}, {"at", ToJson(t.at)}, {"view", t.view}, {"origin", ToJson(t.origin)}, {"revisions", revisions}};
    if (IsOfHarness(t.kind)) {
        j["source"] = t.source;
        j["scale"] = t.scale;
    }
    if (t.kind == TableKind::Custom) {
        j["cells"] = t.cells;
    }
    for (const auto& column : t.columns) {
        j["columns"].push_back({{"key", column.key}, {"title", column.title}});
    }
    return j;
}

Table TableFrom(const json& j) {
    Table t;
    t.id = package::WholeNumber(j.at("id"));
    t.kind = ValueOf(kTableKinds, j.at("kind"));
    t.at = Vec2From(j.at("at"));
    t.view = package::WholeNumber(j.at("view"));
    t.origin = Vec2From(j.at("origin"));
    if (IsOfHarness(t.kind)) {
        t.source = j.at("source").get<std::string>();
        t.scale = Positive(j.at("scale"));
    }
    if (t.kind == TableKind::Custom) {
        t.cells = j.at("cells").get<std::vector<std::vector<std::string>>>();
        if (t.cells.empty() || t.cells.front().empty() ||
            std::any_of(t.cells.begin(), t.cells.end(), [&](const auto& row) { return row.size() != t.cells.front().size(); })) {
            throw std::runtime_error("the rows of a table are not equally long");
        }
    }
    for (const auto& column : ListIn(j, "columns")) {
        t.columns.push_back({column.at("key").get<std::string>(), column.at("title").get<std::string>()});
    }
    for (const auto& revision : j.at("revisions")) {
        t.revisions.push_back({revision.at("name").get<std::string>(), revision.at("description").get<std::string>(), revision.at("date").get<std::string>()});
    }
    return t;
}

json ToJson(const CenterItem& c) {
    return {{"id", c.id}, {"view", c.view}, {"kind", NameOf(kCenterKinds, c.kind)}, {"anchors", ToJson(c.anchors)}};
}

CenterItem CenterFrom(const json& j) {
    CenterItem c{package::WholeNumber(j.at("id")), package::WholeNumber(j.at("view")), ValueOf(kCenterKinds, j.at("kind")), AnchorsFrom(j.at("anchors"))};
    const auto count = c.anchors.size();
    if (c.kind == CenterKind::Mark ? count != 1 : c.kind == CenterKind::Line ? count != 2 : count < 3) {
        throw std::runtime_error("a center line is incomplete");
    }
    return c;
}

json ToJson(const SheetSketch& s) {
    json points = json::array();
    for (const auto& p : s.points) {
        points.push_back(ToJson(p));
    }
    return {{"id", s.id}, {"view", s.view}, {"kind", NameOf(kSketchKinds, s.kind)}, {"points", points}, {"style", NameOf(kSketchStyles, s.style)}, {"text", s.text}};
}

SheetSketch SketchFrom(const json& j) {
    SheetSketch s{package::WholeNumber(j.at("id")), package::WholeNumber(j.at("view")), ValueOf(kSketchKinds, j.at("kind")), {}, ValueOf(kSketchStyles, j.at("style")), j.at("text").get<std::string>()};
    for (const auto& p : j.at("points")) {
        s.points.push_back(Vec2From(p));
    }
    const auto count = s.points.size();
    if (s.kind == SketchKind::Line ? count < 2 : count != (s.kind == SketchKind::Tag ? 1U : s.kind == SketchKind::Arc ? 3U : 2U)) {
        throw std::runtime_error("a line on the sheet is incomplete");
    }
    return s;
}

json ToJson(const SheetPicture& p) {
    return {{"id", p.id}, {"at", ToJson(p.at)}, {"width", p.width}, {"height", p.height}, {"data", *p.data}};
}

SheetPicture PictureFrom(const json& j) {
    return {package::WholeNumber(j.at("id")), Vec2From(j.at("at")), Positive(j.at("width")), Positive(j.at("height")),
            std::make_shared<const std::string>(j.at("data").get<std::string>())};
}

} // namespace detail

} // namespace spark3d::drawing
