// Views and title blocks in the file of a drawing.
#include "spark3d/drawing/drawing_file.hpp"

#include "drawing_json.hpp"
#include "spark3d/package/json_numbers.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <utility>

namespace spark3d::drawing {

using nlohmann::json;

namespace detail {

namespace {

// These names are in saved files. Add new ones, but never change or reuse an existing one.
constexpr std::array kOverlayKinds{
    NamedValue<Overlay::Kind>{Overlay::Kind::Arrangement, "arrangement"}, NamedValue<Overlay::Kind>{Overlay::Kind::Turn, "turn"},
    NamedValue<Overlay::Kind>{Overlay::Kind::Slide, "slide"}, NamedValue<Overlay::Kind>{Overlay::Kind::Parameter, "parameter"}};

constexpr std::array kBuildingViews{
    NamedValue<BuildingView::Kind>{BuildingView::Kind::Plan, "plan"}, NamedValue<BuildingView::Kind>{BuildingView::Kind::Ceiling, "ceiling"},
    NamedValue<BuildingView::Kind>{BuildingView::Kind::Section, "section"}, NamedValue<BuildingView::Kind>{BuildingView::Kind::Elevation, "elevation"}};

constexpr std::array kBuildingPhases{
    NamedValue<BuildingView::Phase>{BuildingView::Phase::After, "after"}, NamedValue<BuildingView::Phase>{BuildingView::Phase::Before, "before"},
    NamedValue<BuildingView::Phase>{BuildingView::Phase::Demolition, "demolition"}, NamedValue<BuildingView::Phase>{BuildingView::Phase::Everything, "everything"}};

constexpr std::array kViewKinds{
    NamedValue<ViewKind>{ViewKind::Base, "base"}, NamedValue<ViewKind>{ViewKind::Projected, "projected"},
    NamedValue<ViewKind>{ViewKind::Auxiliary, "auxiliary"}, NamedValue<ViewKind>{ViewKind::Section, "section"},
    NamedValue<ViewKind>{ViewKind::Detail, "detail"},
    NamedValue<ViewKind>{ViewKind::Draft, "draft"}};

Vec3 Vec3From(const json& j) { return {Number(j.at(0)), Number(j.at(1)), Number(j.at(2))}; }

constexpr std::array kAligns{NamedValue<Align>{Align::Left, "left"}, NamedValue<Align>{Align::Center, "center"},
                             NamedValue<Align>{Align::Right, "right"}};

json BuildingJson(const BuildingView& b) {
    return {{"kind", NameOf(kBuildingViews, b.kind)}, {"level", b.level}, {"cutHeight", b.cutHeight}, {"at", ToJson(b.at)}, {"direction", b.direction}, {"depth", b.depth}, {"rooms", b.rooms}, {"marks", b.marks}, {"axes", b.axes}, {"hatch", b.hatch}, {"site", b.site}, {"phase", NameOf(kBuildingPhases, b.phase)}};
}

BuildingView BuildingFrom(const json& j) {
    BuildingView b;
    b.kind = ValueOf(kBuildingViews, j.at("kind"));
    b.level = j.at("level").get<std::string>();
    b.cutHeight = Number(j.at("cutHeight"));
    b.at = Vec3From(j.at("at"));
    b.direction = Number(j.at("direction"));
    b.depth = std::max(0.0, Number(j.at("depth")));
    b.rooms = Switch(j, "rooms");
    b.marks = Switch(j, "marks");
    b.axes = Switch(j, "axes");
    b.hatch = Switch(j, "hatch");
    b.site = j.contains("site") && Switch(j, "site");
    if (const auto phase = j.find("phase"); phase != j.end()) { // The first drawings of buildings had none.
        b.phase = ValueOf(kBuildingPhases, *phase);
    }
    return b;
}

} // namespace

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
    json breakOuts = json::array();
    for (const auto& part : v.breakOuts) {
        json outline = json::array();
        for (const auto& p : part.outline) {
            outline.push_back(ToJson(p));
        }
        breakOuts.push_back({{"outline", outline}, {"smooth", part.smooth}, {"depth", part.depth ? json(*part.depth) : json()}});
    }
    json slices = json::array();
    for (const auto& slice : v.slices) {
        slices.push_back({{"source", slice.source}, {"from", ToJson(slice.from)}, {"to", ToJson(slice.to)}});
    }
    json out{{"breaks", breaks},
            {"crop", v.crop ? json{{"round", v.crop->round}, {"from", ToJson(v.crop->from)}, {"to", ToJson(v.crop->to)}} : json()},
            {"breakOuts", breakOuts},
            {"slices", slices},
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
            {"detailRadius", v.detailRadius},
            {"annotations", v.annotations},
            {"shaded", v.shaded},
            {"flat", v.flat},
            {"bendNotes", v.bendNotes},
            {"arrangement", v.arrangement},
            {"source", v.source}};
    // Only what is not as usual, so that the file stays small.
    for (const auto& p : v.cutBends) {
        out["cutBends"].push_back(ToJson(p));
    }
    if (!v.cutUnfolds) {
        out["cutUnfolds"] = false;
    }
    if (!v.whole.empty()) {
        out["whole"] = v.whole;
    }
    if (!v.bodies.empty()) {
        out["bodies"] = v.bodies;
    }
    if (v.building) {
        out["building"] = BuildingJson(*v.building);
    }
    if (!v.threads) {
        out["threads"] = false;
    }
    if (v.detailHalf) {
        out["detailHalf"] = ToJson(*v.detailHalf);
    }
    if (v.isFree) {
        out["isFree"] = true;
    }
    for (const auto& overlay : v.overlays) {
        out["overlays"].push_back({{"kind", NameOf(kOverlayKinds, overlay.kind)}, {"arrangement", overlay.arrangement}, {"target", overlay.target}, {"value", overlay.value}});
    }
    if (const auto& c = v.centers; !(c == CenterOptions{})) {
        out["centers"] = {{"marks", c.marks}, {"lines", c.lines}, {"arcs", c.arcs}, {"patterns", c.patterns}, {"smallest", c.smallest}, {"largest", c.largest}};
    }
    return out;
}

View ViewFrom(const json& j) {
    View v;
    v.id = package::WholeNumber(j.at("id"));
    v.kind = ValueOf(kViewKinds, j.at("kind"));
    v.parent = package::WholeNumber(j.at("parent"));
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
    v.annotations = Switch(j, "annotations");
    v.shaded = Switch(j, "shaded");
    v.flat = j.value("flat", std::string());
    v.bendNotes = !j.contains("bendNotes") || Switch(j, "bendNotes");
    v.cutUnfolds = !j.contains("cutUnfolds") || Switch(j, "cutUnfolds");
    for (const auto& body : ListIn(j, "whole")) {
        v.whole.push_back(body.get<std::string>());
    }
    for (const auto& body : ListIn(j, "bodies")) {
        v.bodies.push_back(body.get<std::string>());
    }
    if (const auto it = j.find("building"); it != j.end()) {
        v.building = BuildingFrom(*it);
        v.frame = FrameOf(*v.building);
    }
    v.threads = !j.contains("threads") || Switch(j, "threads");
    v.arrangement = package::WholeNumber(j, "arrangement", 0);
    v.source = std::max(0, package::WholeNumber(j, "source", 0));
    for (const auto& part : ListIn(j, "breaks")) {
        v.breaks.push_back({part.at("upright").get<bool>(), Number(part.at("from")), Number(part.at("to")), part.at("ofParent").get<bool>()});
    }
    if (const auto it = j.find("crop"); it != j.end() && !it->is_null()) {
        v.crop = Region{it->at("round").get<bool>(), Vec2From(it->at("from")), Vec2From(it->at("to"))};
    }
    for (const auto& part : ListIn(j, "breakOuts")) {
        BreakOut breakOut;
        for (const auto& p : part.at("outline")) {
            breakOut.outline.push_back(Vec2From(p));
        }
        breakOut.smooth = part.at("smooth").get<bool>();
        if (!part.at("depth").is_null()) {
            breakOut.depth = Number(part.at("depth"));
        }
        if (IsUsable(breakOut)) {
            v.breakOuts.push_back(std::move(breakOut));
        }
    }
    for (const auto& slice : ListIn(j, "slices")) {
        v.slices.push_back({package::WholeNumber(slice.at("source")), Vec2From(slice.at("from")), Vec2From(slice.at("to"))});
    }
    for (const auto& p : ListIn(j, "cutBends")) {
        v.cutBends.push_back(Vec2From(p));
    }
    if (const auto it = j.find("detailHalf"); it != j.end()) {
        const Vec2 half = Vec2From(*it);
        v.detailHalf = Vec2{std::abs(half.u), std::abs(half.v)};
    }
    v.isFree = Switch(j, "isFree");
    for (const auto& overlay : ListIn(j, "overlays")) {
        v.overlays.push_back({ValueOf(kOverlayKinds, overlay.at("kind")), package::WholeNumber(overlay.at("arrangement")), overlay.at("target").get<std::string>(), Number(overlay.at("value"))});
    }
    if (const auto it = j.find("centers"); it != j.end()) {
        v.centers = {it->at("marks").get<bool>(), it->at("lines").get<bool>(), it->at("arcs").get<bool>(), it->at("patterns").get<bool>(), Number(it->at("smallest")), Number(it->at("largest"))};
    }
    return v;
}

} // namespace detail

} // namespace spark3d::drawing
