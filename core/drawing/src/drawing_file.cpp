#include "spark3d/drawing/drawing_file.hpp"
#include "spark3d/package/json_numbers.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>
#include <utility>

namespace spark3d::drawing {

namespace {

using nlohmann::json;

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

template <typename Enum>
struct NamedValue {
    Enum value;
    const char* name;
};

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
constexpr std::array kBalloonShapes{
    NamedValue<BalloonShape>{BalloonShape::Circle, "circle"}, NamedValue<BalloonShape>{BalloonShape::Split, "split"},
    NamedValue<BalloonShape>{BalloonShape::Hexagon, "hexagon"}, NamedValue<BalloonShape>{BalloonShape::Square, "square"},
    NamedValue<BalloonShape>{BalloonShape::Plain, "plain"}};
constexpr std::array kPenNames{
    NamedValue<Pen>{Pen::Outline, "outline"}, NamedValue<Pen>{Pen::Tangent, "tangent"}, NamedValue<Pen>{Pen::Hidden, "hidden"},
    NamedValue<Pen>{Pen::Center, "center"}, NamedValue<Pen>{Pen::Thin, "thin"}, NamedValue<Pen>{Pen::Cut, "cut"},
    NamedValue<Pen>{Pen::Frame, "frame"}, NamedValue<Pen>{Pen::Phantom, "phantom"}, NamedValue<Pen>{Pen::Text, "text"}};
constexpr std::array kLinePatterns{
    NamedValue<LinePattern>{LinePattern::Usual, "usual"}, NamedValue<LinePattern>{LinePattern::Solid, "solid"},
    NamedValue<LinePattern>{LinePattern::Dashed, "dashed"}, NamedValue<LinePattern>{LinePattern::Dotted, "dotted"},
    NamedValue<LinePattern>{LinePattern::Center, "center"}, NamedValue<LinePattern>{LinePattern::Phantom, "phantom"}};
constexpr std::array kArrowHeads{
    NamedValue<ArrowHead>{ArrowHead::Filled, "filled"}, NamedValue<ArrowHead>{ArrowHead::Open, "open"},
    NamedValue<ArrowHead>{ArrowHead::Dot, "dot"}, NamedValue<ArrowHead>{ArrowHead::Slash, "slash"}};
constexpr std::array kTextPlaces{
    NamedValue<TextPlace>{TextPlace::Standard, "standard"}, NamedValue<TextPlace>{TextPlace::Above, "above"}, NamedValue<TextPlace>{TextPlace::InLine, "inLine"}};
constexpr std::array kViewKinds{
    NamedValue<ViewKind>{ViewKind::Base, "base"}, NamedValue<ViewKind>{ViewKind::Projected, "projected"},
    NamedValue<ViewKind>{ViewKind::Auxiliary, "auxiliary"}, NamedValue<ViewKind>{ViewKind::Section, "section"},
    NamedValue<ViewKind>{ViewKind::Detail, "detail"},
    NamedValue<ViewKind>{ViewKind::Draft, "draft"}};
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
constexpr std::array kDimensionStandards{NamedValue<DimensionStandard>{DimensionStandard::Asme, "asme"},
                                          NamedValue<DimensionStandard>{DimensionStandard::Iso, "iso"}};
constexpr std::array kReaches{NamedValue<ToleranceReach>{ToleranceReach::Feature, "feature"},
                              NamedValue<ToleranceReach>{ToleranceReach::AllAround, "allAround"},
                              NamedValue<ToleranceReach>{ToleranceReach::AllOver, "allOver"}};
constexpr std::array kBlockCorners{NamedValue<BlockCorner>{BlockCorner::LowerRight, "lowerRight"},
                                   NamedValue<BlockCorner>{BlockCorner::LowerLeft, "lowerLeft"},
                                   NamedValue<BlockCorner>{BlockCorner::UpperRight, "upperRight"},
                                   NamedValue<BlockCorner>{BlockCorner::UpperLeft, "upperLeft"}};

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
    NamedValue<WeldKind>{WeldKind::U, "u"}, NamedValue<WeldKind>{WeldKind::J, "j"},
    NamedValue<WeldKind>{WeldKind::FlareV, "flareV"}, NamedValue<WeldKind>{WeldKind::FlareBevel, "flareBevel"},
    NamedValue<WeldKind>{WeldKind::Plug, "plug"}, NamedValue<WeldKind>{WeldKind::Spot, "spot"},
    NamedValue<WeldKind>{WeldKind::Seam, "seam"}, NamedValue<WeldKind>{WeldKind::Back, "back"},
    NamedValue<WeldKind>{WeldKind::Surfacing, "surfacing"}, NamedValue<WeldKind>{WeldKind::Edge, "edge"}};
constexpr std::array kWeldContours{
    NamedValue<WeldContour>{WeldContour::None, "none"}, NamedValue<WeldContour>{WeldContour::Flush, "flush"},
    NamedValue<WeldContour>{WeldContour::Convex, "convex"}, NamedValue<WeldContour>{WeldContour::Concave, "concave"}};
constexpr std::array kWeldStandards{NamedValue<WeldStandard>{WeldStandard::Aws, "aws"},
                                    NamedValue<WeldStandard>{WeldStandard::Iso, "iso"}};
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
double NotNegative(const json& j) {
    const double value = Number(j);
    if (value < 0.0) {
        throw std::runtime_error("a size is negative");
    }
    return value;
}
Vec2 Vec2From(const json& j) { return {Number(j.at(0)), Number(j.at(1))}; }
Vec3 Vec3From(const json& j) { return {Number(j.at(0)), Number(j.at(1)), Number(j.at(2))}; }

/// A switch that older files do not have.
bool Switch(const json& j, const char* name) {
    const auto it = j.find(name);
    return it != j.end() && it->get<bool>();
}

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

json ToJson(const Balloon& s) {
    json j{{"kind", "balloon"}, {"body", s.body}};
    if (s.shape != BalloonShape::Circle) {
        j["shape"] = NameOf(kBalloonShapes, s.shape);
    }
    return j;
}
json ToJson(const OwnSign& s) {
    return {{"kind", "own"}, {"symbol", s.symbol}, {"scale", s.scale}, {"angle", s.angle}, {"leader", s.hasLeader}, {"values", s.values}};
}
json ToJson(const Datum& s) { return {{"kind", "datum"}, {"letter", s.letter}}; }
json ToJson(const SurfaceTexture& s) {
    return {{"kind", "surface"}, {"process", NameOf(kSurfaceProcesses, s.process)}, {"value", s.value}};
}
json ToJson(const GeometricTolerance& s) {
    json j{{"kind", "tolerance"},
           {"characteristic", NameOf(kCharacteristics, s.characteristic)},
           {"diameter", s.diameter},
           {"value", s.value},
           {"datums", s.datums}};
    for (const auto& row : s.more) {
        json r{{"diameter", row.diameter}, {"value", row.value}, {"datums", row.datums}};
        if (row.characteristic) {
            r["characteristic"] = NameOf(kCharacteristics, *row.characteristic);
        }
        j["more"].push_back(std::move(r));
    }
    if (s.reach != ToleranceReach::Feature) {
        j["reach"] = NameOf(kReaches, s.reach);
    }
    return j;
}
json ToJson(const WeldSign& s) {
    return {{"weld", NameOf(kWeldKinds, s.kind)},
            {"size", s.size},
            {"length", s.length},
            {"angle", s.angle},
            {"root", s.root},
            {"contour", NameOf(kWeldContours, s.contour)},
            {"finish", s.finish}};
}
json ToJson(const Weld& s) {
    json j{{"kind", "weld"},
           {"tail", s.tail},
           {"allAround", s.allAround},
           {"onSite", s.onSite},
           {"staggered", s.staggered},
           {"standard", NameOf(kWeldStandards, s.standard)}};
    if (s.arrow) {
        j["arrow"] = ToJson(*s.arrow);
    }
    if (s.other) {
        j["other"] = ToJson(*s.other);
    }
    return j;
}
json ToJson(const Sign& s) {
    return std::visit([](const auto& sign) { return ToJson(sign); }, s);
}

WeldSign WeldSignFrom(const json& j) {
    const auto text = [&j](const char* name) { return j.at(name).get<std::string>(); };
    return {ValueOf(kWeldKinds, j.at("weld")), text("size"), text("length"), text("angle"), text("root"),
            ValueOf(kWeldContours, j.at("contour")), text("finish")};
}

Weld WeldFrom(const json& j) {
    Weld weld;
    weld.tail = j.at("tail").get<std::string>();
    weld.allAround = j.at("allAround").get<bool>();
    weld.onSite = j.at("onSite").get<bool>();
    weld.arrow.reset();
    if (j.contains("side")) { // Before version 4, both sides were the same.
        const WeldSign sign{ValueOf(kWeldKinds, j.at("weld")), j.at("size").get<std::string>(), j.at("length").get<std::string>(),
                            {}, {}, WeldContour::None, {}};
        const auto side = j.at("side").get<std::string>();
        if (side != "other") {
            weld.arrow = sign;
        }
        if (side != "arrow") {
            weld.other = sign;
        }
        return weld;
    }
    weld.staggered = j.at("staggered").get<bool>();
    weld.standard = ValueOf(kWeldStandards, j.at("standard"));
    if (const auto side = j.find("arrow"); side != j.end()) {
        weld.arrow = WeldSignFrom(*side);
    }
    if (const auto side = j.find("other"); side != j.end()) {
        weld.other = WeldSignFrom(*side);
    }
    if (!weld.arrow && !weld.other) {
        throw std::runtime_error("a weld symbol has no weld");
    }
    return weld;
}

Sign SignFrom(const json& sign) {
    const auto text = [&sign](const char* name) { return sign.at(name).get<std::string>(); };
    const auto kind = text("kind");
    if (kind == "balloon") {
        const auto shape = sign.find("shape");
        return Balloon{text("body"), shape == sign.end() ? BalloonShape::Circle : ValueOf(kBalloonShapes, *shape)};
    }
    if (kind == "own") {
        const double scale = Positive(sign.at("scale"));
        if (scale > 1000.0) {
            throw std::runtime_error("a symbol is too large");
        }
        return OwnSign{package::WholeNumber(sign.at("symbol")), scale, Number(sign.at("angle")), sign.at("leader").get<bool>(), sign.at("values").get<std::map<std::string, std::string>>()};
    }
    if (kind == "datum") {
        return Datum{text("letter")};
    }
    if (kind == "surface") {
        return SurfaceTexture{ValueOf(kSurfaceProcesses, sign.at("process")), text("value")};
    }
    if (kind == "tolerance") {
        GeometricTolerance out{ValueOf(kCharacteristics, sign.at("characteristic")), sign.at("diameter").get<bool>(),
                               text("value"), sign.at("datums").get<std::vector<std::string>>()};
        for (const auto& r : ListIn(sign, "more")) {
            ToleranceRow row{std::nullopt, r.at("diameter").get<bool>(), r.at("value").get<std::string>(), r.at("datums").get<std::vector<std::string>>()};
            if (const auto what = r.find("characteristic"); what != r.end()) {
                row.characteristic = ValueOf(kCharacteristics, *what);
            }
            out.more.push_back(std::move(row));
        }
        if (const auto reach = sign.find("reach"); reach != sign.end()) {
            out.reach = ValueOf(kReaches, *reach);
        }
        return out;
    }
    if (kind == "weld") {
        return WeldFrom(sign);
    }
    throw std::runtime_error("unknown symbol " + kind);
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

json ToJson(const LayerLook& look) {
    json j = json::object();
    if (look.color) {
        j["color"] = {look.color->red, look.color->green, look.color->blue};
    }
    if (look.width > 0.0) {
        j["width"] = look.width;
    }
    if (look.pattern != LinePattern::Usual) {
        j["pattern"] = NameOf(kLinePatterns, look.pattern);
    }
    if (!look.isShown) {
        j["shown"] = false;
    }
    return j;
}

LayerLook LookFrom(const json& j) {
    LayerLook look;
    if (const auto color = j.find("color"); color != j.end()) {
        look.color = Color{package::WholeNumber<std::uint8_t>(color->at(0)), package::WholeNumber<std::uint8_t>(color->at(1)), package::WholeNumber<std::uint8_t>(color->at(2))};
    }
    if (const auto width = j.find("width"); width != j.end()) {
        look.width = std::min(Positive(*width), 10.0);
    }
    if (const auto pattern = j.find("pattern"); pattern != j.end()) {
        look.pattern = ValueOf(kLinePatterns, *pattern);
    }
    look.isShown = j.value("shown", true);
    return look;
}

json ToJson(const Styles& styles) {
    json j{{"clearsTexts", styles.clearsTexts}, {"lines", json::object()}, {"layers", json::array()}, {"dimensions", json::array()}, {"texts", json::array()}};
    for (const auto& [pen, look] : styles.pens) {
        j["lines"][NameOf(kPenNames, pen)] = ToJson(look);
    }
    for (const auto& layer : styles.layers) {
        j["layers"].push_back({{"id", layer.id}, {"name", layer.name}, {"look", ToJson(layer.look)}});
    }
    for (const auto& s : styles.dimensions) {
        j["dimensions"].push_back({{"id", s.id},
                                   {"name", s.name},
                                   {"font", s.font},
                                   {"height", s.height},
                                   {"head", NameOf(kArrowHeads, s.head)},
                                   {"arrow", s.arrow},
                                   {"gap", s.gap},
                                   {"overshoot", s.overshoot},
                                   {"place", NameOf(kTextPlaces, s.place)},
                                   {"decimals", s.decimals},
                                   {"otherUnit", s.hasOtherUnit}});
    }
    for (const auto& s : styles.texts) {
        j["texts"].push_back({{"id", s.id}, {"name", s.name}, {"font", s.font}, {"height", s.height}, {"bold", s.isBold}, {"italic", s.isItalic}});
    }
    return j;
}

/// Letters and arrows of a size that fits on a sheet
double SizeFrom(const json& j) {
    const double value = Positive(j);
    if (value > 100.0) {
        throw std::runtime_error("a style is too large");
    }
    return value;
}

Styles StylesFrom(const json& j) {
    Styles styles;
    styles.clearsTexts = j.value("clearsTexts", true);
    for (const auto& [name, look] : j.at("lines").items()) {
        styles.pens[ValueOf(kPenNames, json(name))] = LookFrom(look);
    }
    for (const auto& each : j.at("layers")) {
        styles.layers.push_back({package::WholeNumber(each.at("id")), each.at("name").get<std::string>(), LookFrom(each.at("look"))});
    }
    styles.dimensions.clear();
    for (const auto& each : j.at("dimensions")) {
        styles.dimensions.push_back({package::WholeNumber(each.at("id")), each.at("name").get<std::string>(), each.at("font").get<std::string>(), SizeFrom(each.at("height")),
                                     ValueOf(kArrowHeads, each.at("head")), SizeFrom(each.at("arrow")), NotNegative(each.at("gap")), NotNegative(each.at("overshoot")),
                                     ValueOf(kTextPlaces, each.at("place")), std::clamp(package::WholeNumber(each.at("decimals")), 0, 6), each.at("otherUnit").get<bool>()});
    }
    styles.texts.clear();
    for (const auto& each : j.at("texts")) {
        styles.texts.push_back({package::WholeNumber(each.at("id")), each.at("name").get<std::string>(), each.at("font").get<std::string>(), SizeFrom(each.at("height")),
                                each.at("bold").get<bool>(), each.at("italic").get<bool>()});
    }
    if (styles.dimensions.empty() || styles.texts.empty()) {
        throw std::runtime_error("there is no style");
    }
    return styles;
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
            return Out::Failure("The drawing was made by a newer version of SPARK3D");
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
