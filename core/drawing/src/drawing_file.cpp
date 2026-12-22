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

constexpr int kVersion = 1;

template <typename Enum>
struct NamedValue {
    Enum value;
    const char* name;
};

// These names are in saved files. Add new ones, but never change or reuse an existing one.
constexpr std::array kViewKinds{
    NamedValue<ViewKind>{ViewKind::Base, "base"},           NamedValue<ViewKind>{ViewKind::Projected, "projected"},
    NamedValue<ViewKind>{ViewKind::Auxiliary, "auxiliary"}, NamedValue<ViewKind>{ViewKind::Section, "section"},
    NamedValue<ViewKind>{ViewKind::Detail, "detail"}};
constexpr std::array kAnchorKinds{
    NamedValue<AnchorKind>{AnchorKind::Start, "start"},   NamedValue<AnchorKind>{AnchorKind::End, "end"},
    NamedValue<AnchorKind>{AnchorKind::Middle, "middle"}, NamedValue<AnchorKind>{AnchorKind::Center, "center"},
    NamedValue<AnchorKind>{AnchorKind::Low, "low"},       NamedValue<AnchorKind>{AnchorKind::High, "high"},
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

json ToJson(const View& v) {
    return {{"id", v.id},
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
                       {"date", block.date}};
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
        drawing.titleBlock = {block.at("title").get<std::string>(), block.at("number").get<std::string>(),
                              block.at("author").get<std::string>(), block.at("revision").get<std::string>(),
                              block.at("date").get<std::string>()};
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
            drawing.sheets.push_back(std::move(sheet));
        }
        Check(drawing);
        return Out::Success(std::move(drawing));
    } catch (const std::exception& ex) {
        return Out::Failure(std::string("The drawing is damaged: ") + ex.what());
    }
}

} // namespace spark3d::drawing
