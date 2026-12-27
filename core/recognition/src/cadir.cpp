#include "spark3d/package/json_numbers.hpp"
#include "cadir.hpp"

#include <BRepBuilderAPI_MakeEdge.hxx>
#include <Geom_BSplineCurve.hxx>
#include <Precision.hxx>
#include <Standard_Failure.hxx>
#include <gp_Ax2.hxx>
#include <gp_Circ.hxx>
#include <gp_Elips.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <cmath>
#include <set>
#include <utility>

namespace spark3d::recognition::cadir {

namespace {

constexpr int kLongestWay = 8; // From one datum to the next
constexpr double kFullTurn = 6.283185307179586;

/// Where the axes of a sketch lie in space.
struct Frame {
    gp_Pnt origin;
    gp_Vec x;
    gp_Vec y;

    [[nodiscard]] gp_Pnt Place(double u, double v) const { return origin.Translated(x * u + y * v); }
    [[nodiscard]] std::optional<gp_Pnt> Place(const Json& uv) const {
        const Json& u = At(uv, "u");
        const Json& v = At(uv, "v");
        return u.is_number() && v.is_number() ? std::optional(Place(u.get<double>(), v.get<double>())) : std::nullopt;
    }
    /// The axes at another place.
    [[nodiscard]] gp_Ax2 AxesAt(const gp_Pnt& p) const { return {p, gp_Dir(x.Crossed(y)), gp_Dir(x)}; }
};

std::optional<TopoDS_Edge> Made(BRepBuilderAPI_MakeEdge&& maker) {
    return maker.IsDone() ? std::optional(maker.Edge()) : std::nullopt;
}

std::optional<TopoDS_Edge> SplineOf(const Frame& frame, const Json& curve) {
    const Json& points = At(curve, {"poles", "points"});
    const Json& knots = At(curve, "knots");
    const Json& degree = At(curve, "degree");
    if (Kind(At(curve, "poles")) != "polynomial" || !points.is_array() || points.size() < 2 || !knots.is_array() ||
        !degree.is_number_integer() || At(curve, "periodic") == true) {
        return std::nullopt;
    }
    NCollection_Array1<gp_Pnt> poles(1, static_cast<int>(points.size()));
    for (std::size_t i = 0; i < points.size(); ++i) {
        const auto p = frame.Place(points[i]);
        if (!p) {
            return std::nullopt;
        }
        poles.SetValue(static_cast<int>(i) + 1, *p);
    }
    std::vector<std::pair<double, int>> steps;
    for (const auto& knot : knots) {
        if (!knot.is_number()) {
            return std::nullopt;
        }
        const double at = knot.get<double>();
        if (steps.empty() || at - steps.back().first > 1.0e-12) {
            steps.emplace_back(at, 1);
        } else {
            ++steps.back().second;
        }
    }
    if (steps.size() < 2) {
        return std::nullopt;
    }
    NCollection_Array1<double> places(1, static_cast<int>(steps.size()));
    NCollection_Array1<int> counts(1, static_cast<int>(steps.size()));
    for (std::size_t i = 0; i < steps.size(); ++i) {
        places.SetValue(static_cast<int>(i) + 1, steps[i].first);
        counts.SetValue(static_cast<int>(i) + 1, steps[i].second);
    }
    return Made(BRepBuilderAPI_MakeEdge(new Geom_BSplineCurve(poles, places, counts, package::WholeNumber(degree))));
}

std::optional<TopoDS_Edge> EdgeOf(const Frame& frame, const Json& curve) {
    const std::string kind = Kind(curve);
    const Json& value = At(curve, "value");
    if (kind == "nurbs") {
        return SplineOf(frame, value);
    }
    if (kind == "line") {
        const auto start = frame.Place(At(value, "start"));
        const auto end = frame.Place(At(value, "end"));
        return start && end && start->Distance(*end) > Precision::Confusion()
                   ? Made(BRepBuilderAPI_MakeEdge(*start, *end))
                   : std::nullopt;
    }
    const auto center = frame.Place(At(value, "center"));
    if (!center) {
        return std::nullopt;
    }
    if (kind == "circle" || kind == "arc") {
        const Json& radius = At(value, "radius");
        if (!radius.is_number() || radius.get<double>() <= Precision::Confusion()) {
            return std::nullopt;
        }
        const gp_Circ circle(frame.AxesAt(*center), radius.get<double>());
        if (kind == "circle") {
            return Made(BRepBuilderAPI_MakeEdge(circle));
        }
        const Json& start = At(value, "start");
        const Json& end = At(value, "end");
        if (!start.is_number() || !end.is_number()) {
            return std::nullopt;
        }
        const double from = start.get<double>();
        double to = end.get<double>();
        while (to <= from + 1.0e-12) {
            to += kFullTurn;
        }
        return Made(BRepBuilderAPI_MakeEdge(circle, from, to));
    }
    const Json& radii = At(value, "radii");
    const Json& major = At(value, "major");
    if (kind == "ellipse" && !At(value, "range").is_array() && radii.is_array() && radii.size() == 2 && major.is_array() &&
        major.size() == 2 && radii[0].is_number() && radii[1].is_number() && major[0].is_number() && major[1].is_number()) {
        const double first = radii[0].get<double>();
        const double second = radii[1].get<double>();
        const gp_Dir along(frame.x * major[0].get<double>() + frame.y * major[1].get<double>());
        const gp_Dir normal(frame.x.Crossed(frame.y));
        const gp_Ax2 axes(*center, normal, first >= second ? along : normal.Crossed(along));
        return Made(BRepBuilderAPI_MakeEdge(gp_Elips(axes, std::max(first, second), std::min(first, second))));
    }
    return std::nullopt;
}

/// Leaves out what would only take memory.
bool IsNeeded(int depth, Json::parse_event_t event, Json& parsed) {
    if (event != Json::parse_event_t::key) {
        return true;
    }
    const auto& key = parsed.get_ref<const std::string&>();
    if (depth == 1) {
        return key == "design";
    }
    static const std::set<std::string, std::less<>> kNotNeeded{
        "evaluations", "names",            "source_settings",         "sketch_constraints",         "native_ref",
        "programs",    "spatial_sketches", "spatial_sketch_entities", "spatial_sketch_constraints", "publications",
        "spreadsheets"};
    return !kNotNeeded.contains(key);
}

void Index(const Json& items, std::map<std::string, const Json*>& out) {
    if (items.is_array()) {
        for (const auto& item : items) {
            out.emplace(Text(At(item, "id")), &item);
        }
    }
}

} // namespace

const Json& At(const Json& j, const char* key) {
    static const Json kNothing;
    if (!j.is_object()) {
        return kNothing;
    }
    const auto it = j.find(key);
    return it == j.end() ? kNothing : *it;
}

const Json& At(const Json& j, std::initializer_list<const char*> keys) {
    const Json* at = &j;
    for (const char* key : keys) {
        at = &At(*at, key);
    }
    return *at;
}

std::string Text(const Json& j) {
    return j.is_string() ? j.get<std::string>() : std::string();
}

std::string Kind(const Json& j) {
    return Text(At(j, "kind"));
}

Design::Design(std::string_view text) {
    const Json all = Json::parse(text, IsNeeded);
    design_ = At(all, "design");
    Index(At(design_, "parameters"), parameters_);
    Index(At(design_, "features"), features_);
    Index(At(design_, "sketches"), sketches_);
    if (const Json& entities = At(design_, "sketch_entities"); entities.is_array()) {
        for (const auto& entity : entities) {
            entities_[Text(At(entity, "sketch"))].push_back(&entity);
        }
    }
    Index(At(design_, "sheet_metal_rules"), sheetRules_);
    // The timeline has the order. The list of the features is sorted by their names. Sheet metal
    // parts have a second, short one for the flat pattern.
    const Json* timeline = nullptr;
    if (const Json& containers = At(design_, "containers"); containers.is_array()) {
        for (const auto& container : containers) {
            const Json& members = At(container, {"value", "members"});
            if (Kind(container) == "ordered" && members.is_array() && (!timeline || members.size() > timeline->size())) {
                timeline = &members;
            }
        }
    }
    if (timeline) {
        for (const auto& member : *timeline) {
            if (const Json* step = Kind(member) == "feature" ? Step(Text(At(member, "value"))) : nullptr) {
                steps_.push_back(step);
            }
        }
    }
}

const Json* Design::Step(const std::string& id) const {
    const auto it = features_.find(id);
    return it == features_.end() ? nullptr : it->second;
}

std::optional<SheetRule> Design::SheetRuleOf(const std::string& id) const {
    const auto it = sheetRules_.find(id);
    if (it == sheetRules_.end()) {
        return std::nullopt;
    }
    const auto thickness = Number(At(*it->second, "thickness"));
    const auto radius = Number(At(*it->second, {"bend", "radius"}));
    if (!thickness || !radius || *thickness <= 0.0 || *radius < 0.0) {
        return std::nullopt;
    }
    const Json& allowance = At(*it->second, "allowance");
    return SheetRule{*thickness, *radius, Kind(allowance) == "k_factor" ? Number(At(allowance, "value")) : std::nullopt};
}

std::optional<double> Design::Number(const Json& dimension) const {
    const std::string kind = Kind(dimension);
    const Json& value = At(dimension, "value");
    if (kind == "literal") {
        return value.is_number() ? std::optional(value.get<double>()) : std::nullopt;
    }
    const auto it = parameters_.find(Text(value));
    if ((kind != "parameter" && kind != "negated") || it == parameters_.end()) {
        return std::nullopt;
    }
    const Json& number = At(*it->second, {"value", "value"});
    if (!number.is_number()) {
        return std::nullopt;
    }
    return kind == "negated" ? -number.get<double>() : number.get<double>();
}

bool Design::IsTrue(const Json& dimension) const {
    const std::string kind = Kind(dimension);
    const Json& value = At(dimension, "value");
    if (kind == "literal") {
        return value == true;
    }
    const auto it = parameters_.find(Text(value));
    return it != parameters_.end() && (At(*it->second, {"value", "value"}) == true) == (kind == "parameter");
}

std::string Design::Words(const Json& dimension) const {
    const auto it = parameters_.find(Text(At(dimension, "value")));
    return Kind(dimension) == "literal" ? Text(At(dimension, "value"))
           : it != parameters_.end()    ? Text(At(*it->second, {"value", "value"}))
                                        : std::string();
}

std::vector<Pick> Design::PicksOf(const Json& selection) {
    const Json& picks = At(selection, "picks");
    const Json& list = Kind(picks) == "rule" ? At(picks, {"value", "resolved"}) : At(picks, "value");
    std::vector<Pick> out;
    if (list.is_array()) {
        for (const auto& item : list) {
            const Json& target = At(item, "target");
            const Json& witness = At(item, "witness");
            out.push_back({Kind(target), &At(target, "value"), witness.is_object() ? &witness : nullptr});
        }
    }
    return out;
}

std::optional<gp_Pnt> Design::PointIn(const Json& xyz) {
    const Json& x = At(xyz, "x");
    const Json& y = At(xyz, "y");
    const Json& z = At(xyz, "z");
    return x.is_number() && y.is_number() && z.is_number()
               ? std::optional(gp_Pnt(x.get<double>(), y.get<double>(), z.get<double>()))
               : std::nullopt;
}

std::optional<gp_Dir> Design::DirectionIn(const Json& xyz) {
    const auto p = PointIn(xyz);
    return p && p->Distance(gp_Pnt()) > 1.0e-9 ? std::optional(gp_Dir(p->XYZ())) : std::nullopt;
}

std::optional<gp_Pnt> Design::SketchPointOf(const std::string& id) const {
    for (const auto& [sketch, entities] : entities_) {
        for (const Json* entity : entities) {
            const auto drawn = sketches_.find(sketch);
            if (Text(At(*entity, "id")) != id || drawn == sketches_.end()) {
                continue;
            }
            const Json& definition = At(*entity, "definition");
            const Json& point = Kind(definition) == "defined" ? At(definition, {"value", "solved"}) : At(definition, "value");
            const Json& place = At(*drawn->second, {"plane", "resolved"});
            const auto origin = PointIn(At(place, "origin"));
            const auto x = DirectionIn(At(place, "x_axis"));
            const auto y = DirectionIn(At(place, "y_axis"));
            if (Kind(point) != "point" || !origin || !x || !y) {
                return std::nullopt;
            }
            return Frame{*origin, gp_Vec(*x), gp_Vec(*y)}.Place(At(point, "value"));
        }
    }
    return std::nullopt;
}

std::string Design::SketchWith(const std::string& entity) const {
    for (const auto& [sketch, entities] : entities_) {
        if (std::any_of(entities.begin(), entities.end(), [&](const Json* one) { return Text(At(*one, "id")) == entity; })) {
            return sketch;
        }
    }
    return {};
}

std::optional<DrawnSketch> Design::SketchOf(const std::string& id) const {
    const auto it = sketches_.find(id);
    if (it == sketches_.end()) {
        return std::nullopt;
    }
    const Json& place = At(*it->second, {"plane", "resolved"});
    const auto origin = PointIn(At(place, "origin"));
    const auto x = DirectionIn(At(place, "x_axis"));
    const auto y = DirectionIn(At(place, "y_axis"));
    const auto z = DirectionIn(At(place, "z_axis"));
    if (!origin || !x || !y || std::abs(x->Dot(*y)) > 1.0e-6) {
        return std::nullopt;
    }
    const Frame frame{*origin, gp_Vec(*x), gp_Vec(*y)};
    DrawnSketch out{*origin, z ? *z : x->Crossed(*y), *x, {}, {}};
    const auto entities = entities_.find(id);
    if (entities == entities_.end()) {
        return out;
    }
    for (const Json* entity : entities->second) {
        const Json& definition = At(*entity, "definition");
        const Json& curve = Kind(definition) == "defined" ? At(definition, {"value", "solved"}) : At(definition, "value");
        const bool construction = At(*entity, "construction") == true;
        if (Kind(curve) == "point") {
            const Json& roles = At(*entity, "roles");
            const auto place3 = frame.Place(At(curve, "value"));
            if (place3 && !construction && (!roles.is_array() || roles.empty())) {
                out.marks.push_back(*place3);
            }
            continue;
        }
        std::optional<TopoDS_Edge> edge;
        try {
            edge = EdgeOf(frame, curve);
        } catch (const Standard_Failure&) {
            edge.reset();
        }
        if (edge) {
            out.curves.push_back({Text(At(*entity, "id")), *edge, construction});
        } else if (!construction) {
            out.whole = false;
        }
    }
    return out;
}

const Json* Design::DatumOf(const Json& construction) const {
    const Json& inputs = At(construction, "inputs");
    const Json& after = At(construction, "after");
    if (!inputs.is_array() || inputs.size() != 1 || (after.is_array() && !after.empty()) ||
        Kind(At(inputs[0], {"role", "relation"})) != "coincident") {
        return nullptr;
    }
    const auto picks = PicksOf(At(inputs[0], {"reference", "value"}));
    if (picks.size() != 1) {
        return nullptr;
    }
    const Json* step = picks[0].kind == "datum"            ? Step(Text(At(*picks[0].target, "feature")))
                       : picks[0].kind == "feature_result" ? Step(Text(*picks[0].target))
                                                           : nullptr;
    return step ? &At(*step, {"definition", "operation", "value", "element"}) : picks[0].target;
}

std::optional<PlaneAt> Design::PlaneOf(const Json& construction, int depth) const {
    const Json& place = At(construction, "resolved");
    const auto origin = PointIn(At(place, "origin"));
    const auto normal = DirectionIn(At(place, "normal"));
    if (origin && normal) {
        return PlaneAt{*origin, *normal};
    }
    const Json* datum = depth < kLongestWay ? DatumOf(construction) : nullptr;
    if (!datum) {
        return std::nullopt;
    }
    if (Kind(*datum) == "plane") {
        return PlaneOf(At(*datum, "value"), depth + 1);
    }
    const std::string main = Text(At(*datum, "entity"));
    if (main == "xy_plane" || main == "xz_plane" || main == "yz_plane") {
        return PlaneAt{gp_Pnt(), main == "xy_plane" ? gp_Dir(0, 0, 1) : main == "xz_plane" ? gp_Dir(0, 1, 0) : gp_Dir(1, 0, 0)};
    }
    return std::nullopt;
}

std::optional<gp_Ax1> Design::AxisOf(const Json& construction, int depth) const {
    const Json& place = At(construction, "resolved");
    const auto origin = PointIn(At(place, "origin"));
    const auto direction = DirectionIn(At(place, "direction"));
    if (origin && direction) {
        return gp_Ax1(*origin, *direction);
    }
    const Json* datum = depth < kLongestWay ? DatumOf(construction) : nullptr;
    return datum && Kind(*datum) == "axis" ? AxisOf(At(*datum, "value"), depth + 1) : std::nullopt;
}

} // namespace spark3d::recognition::cadir
