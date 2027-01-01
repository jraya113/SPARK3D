#include "sketch_json.hpp"

#include "base64.hpp"
#include "json_names.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/linked_file.hpp"
#include "spark3d/package/json_numbers.hpp"

#include <algorithm>
#include <array>
#include <exception>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace spark3d::document {

using nlohmann::json;

namespace {

constexpr std::array kEquationKinds{
    NamedValue{CurveEquation::Kind::Parametric, "Parametric"},
    NamedValue{CurveEquation::Kind::Polar, "Polar"},
    NamedValue{CurveEquation::Kind::Explicit, "Explicit"},
};

constexpr std::array kCurveKinds{
    NamedValue{kernel::SketchCurveKind::Line, "Line"},
    NamedValue{kernel::SketchCurveKind::Circle, "Circle"},
    NamedValue{kernel::SketchCurveKind::Arc, "Arc"},
    NamedValue{kernel::SketchCurveKind::Spline, "Spline"},
    NamedValue{kernel::SketchCurveKind::Ellipse, "Ellipse"},
    NamedValue{kernel::SketchCurveKind::ControlSpline, "ControlSpline"},
};

constexpr std::array kConstraintKinds{
    NamedValue{SketchConstraintKind::Coincident, "Coincident"},
    NamedValue{SketchConstraintKind::PointOnCurve, "PointOnCurve"},
    NamedValue{SketchConstraintKind::Horizontal, "Horizontal"},
    NamedValue{SketchConstraintKind::Vertical, "Vertical"},
    NamedValue{SketchConstraintKind::Parallel, "Parallel"},
    NamedValue{SketchConstraintKind::Perpendicular, "Perpendicular"},
    NamedValue{SketchConstraintKind::Tangent, "Tangent"},
    NamedValue{SketchConstraintKind::Concentric, "Concentric"},
    NamedValue{SketchConstraintKind::Equal, "Equal"},
    NamedValue{SketchConstraintKind::Symmetric, "Symmetric"},
    NamedValue{SketchConstraintKind::Distance, "Distance"},
    NamedValue{SketchConstraintKind::PointLineDistance, "PointLineDistance"},
    NamedValue{SketchConstraintKind::Angle, "Angle"},
    NamedValue{SketchConstraintKind::Diameter, "Diameter"},
    NamedValue{SketchConstraintKind::Midpoint, "Midpoint"},
    NamedValue{SketchConstraintKind::Fixed, "Fixed"},
    NamedValue{SketchConstraintKind::HorizontalDistance, "HorizontalDistance"},
    NamedValue{SketchConstraintKind::VerticalDistance, "VerticalDistance"},
    NamedValue{SketchConstraintKind::Radius, "Radius"},
    NamedValue{SketchConstraintKind::LineDiameter, "LineDiameter"},
};

constexpr std::array kSpaceCurveKinds{
    NamedValue{SpaceCurveKind::Line, "Line"},
    NamedValue{SpaceCurveKind::Spline, "Spline"},
};
constexpr std::array kSpaceRules{
    NamedValue{SpaceRule::AlongX, "AlongX"},
    NamedValue{SpaceRule::AlongY, "AlongY"},
    NamedValue{SpaceRule::AlongZ, "AlongZ"},
    NamedValue{SpaceRule::Parallel, "Parallel"},
    NamedValue{SpaceRule::Perpendicular, "Perpendicular"},
    NamedValue{SpaceRule::EqualLength, "EqualLength"},
    NamedValue{SpaceRule::Length, "Length"},
    NamedValue{SpaceRule::Angle, "Angle"},
    NamedValue{SpaceRule::Tangent, "Tangent"},
};

} // namespace

json ToJson(const SpaceSketch& sketch) {
    json j{{"nextId", sketch.nextId}, {"points", json::array()}, {"curves", json::array()}, {"constraints", json::array()}};
    for (const auto& p : sketch.points) {
        json point{{"id", p.id}, {"at", ToJson(p.at)}};
        if (p.fixed) {
            point["fixed"] = true;
        }
        if (p.bend > 0.0) {
            point["bend"] = Finite(p.bend);
        }
        if (p.anchor) {
            point["anchor"] = {{"body", p.anchor->bodyId}, {"edge", p.anchor->edgeId}, {"at", Finite(p.anchor->at)}};
        }
        j["points"].push_back(std::move(point));
    }
    for (const auto& c : sketch.curves) {
        j["curves"].push_back({{"id", c.id}, {"kind", NameOf(kSpaceCurveKinds, c.kind)}, {"points", c.points}});
        if (c.construction) {
            j["curves"].back()["construction"] = true;
        }
    }
    for (const auto& c : sketch.constraints) {
        json rule{{"id", c.id}, {"rule", NameOf(kSpaceRules, c.rule)}, {"a", c.a}};
        if (NeedsTwoCurves(c.rule)) {
            rule["b"] = c.b;
        }
        if (HasSize(c.rule)) {
            rule["value"] = Finite(c.value);
        }
        if (!c.formula.empty()) {
            rule["formula"] = c.formula;
        }
        j["constraints"].push_back(std::move(rule));
    }
    return j;
}

SpaceSketch SpaceSketchFrom(const json& j) {
    SpaceSketch sketch;
    int highest = 0;
    for (const auto& p : j.at("points")) {
        SpacePoint point{package::WholeNumber(p.at("id")), Vec3From(p.at("at")), p.value("fixed", false)};
        point.bend = p.value("bend", 0.0);
        if (const auto anchor = p.find("anchor"); anchor != p.end()) {
            point.anchor = EdgeAnchor{anchor->at("body").get<std::string>(), anchor->at("edge").get<std::string>(),
                                      anchor->at("at").get<double>()};
        }
        highest = std::max(highest, point.id);
        sketch.points.push_back(std::move(point));
    }
    for (const auto& c : j.at("curves")) {
        sketch.curves.push_back({package::WholeNumber(c.at("id")), ValueOf(kSpaceCurveKinds, c.at("kind").get<std::string>()),
                                 package::WholeNumbers(c.at("points")), c.value("construction", false)});
        highest = std::max(highest, sketch.curves.back().id);
    }
    for (const auto& c : j.value("constraints", json::array())) {
        sketch.constraints.push_back({package::WholeNumber(c.at("id")), ValueOf(kSpaceRules, c.at("rule").get<std::string>()),
                                      package::WholeNumber(c.at("a")), package::WholeNumber(c, "b", 0), c.value("value", 0.0),
                                      c.value("formula", std::string())});
        highest = std::max(highest, sketch.constraints.back().id);
    }
    sketch.nextId = std::max(highest + 1, package::WholeNumber(j, "nextId", 1));
    return sketch;
}

json ToJson(const SketchData& sketch) {
    json j;
    j["nextId"] = sketch.nextId;
    j["points"] = json::array();
    for (const auto& p : sketch.points) {
        j["points"].push_back(
            {{"id", p.id}, {"at", json::array({Finite(p.at.u), Finite(p.at.v)})}, {"fixed", p.fixed}});
        if (!p.source.empty()) {
            j["points"].back()["source"] = p.source;
        }
    }
    j["curves"] = json::array();
    for (const auto& c : sketch.curves) {
        j["curves"].push_back({{"id", c.id},
                               {"kind", NameOf(kCurveKinds, c.kind)},
                               {"points", c.points},
                               {"radius", Finite(c.radius)},
                               {"construction", c.construction},
                               {"fixed", c.fixed},
                               {"sourceBody", c.sourceBodyId},
                               {"sourceEdge", c.sourceEdgeId}});
        if (c.centerline) {
            j["curves"].back()["centerline"] = true;
        }
        if (!c.equation.Empty()) {
            j["curves"].back()["equation"] = {{"kind", NameOf(kEquationKinds, c.equation.kind)},
                                              {"first", c.equation.first},
                                              {"second", c.equation.second},
                                              {"from", c.equation.from},
                                              {"to", c.equation.to}};
        }
    }
    j["constraints"] = json::array();
    for (const auto& c : sketch.constraints) {
        j["constraints"].push_back({{"id", c.id},
                                    {"kind", NameOf(kConstraintKinds, c.kind)},
                                    {"points", c.points},
                                    {"curves", c.curves},
                                    {"value", Finite(c.value)},
                                    {"flipped", c.flipped}});
        if (!c.formula.empty()) {
            j["constraints"].back()["formula"] = c.formula;
        }
        if (c.driven) {
            j["constraints"].back()["driven"] = true;
        }
        if (c.placed) {
            j["constraints"].back()["place"] = json::array({Finite(c.place.u), Finite(c.place.v)});
        }
    }
    for (const auto& image : sketch.images) {
        j["images"].push_back({{"id", image.id},
                               {"line", image.line},
                               {"name", image.name},
                               {"aspect", Finite(image.aspect)},
                               {"opacity", Finite(image.opacity)},
                               {"data", EncodeBase64(*image.data)}});
    }
    for (const auto& t : sketch.texts) {
        json outlines = json::array();
        for (const auto& c : t.outlines) {
            json points = json::array();
            for (const auto& p : c.points) {
                points.push_back(json::array({Finite(p.u), Finite(p.v)}));
            }
            outlines.push_back({{"kind", NameOf(kCurveKinds, c.kind)}, {"points", points}});
        }
        j["texts"].push_back({{"id", t.id},
                              {"anchor", t.anchor},
                              {"text", t.text},
                              {"font", t.font},
                              {"height", Finite(t.height)},
                              {"angle", Finite(t.angleDegrees)},
                              {"outlines", outlines}});
    }
    return j;
}

SketchData SketchFrom(const json& j) {
    SketchData sketch;
    sketch.nextId = package::WholeNumber(j.at("nextId"));
    for (const auto& p : j.at("points")) {
        sketch.points.push_back({package::WholeNumber(p.at("id")),
                                 {p.at("at").at(0).get<double>(), p.at("at").at(1).get<double>()},
                                 p.at("fixed").get<bool>(), p.value("source", std::string())});
    }
    for (const auto& c : j.at("curves")) {
        sketch.curves.push_back({package::WholeNumber(c.at("id")), ValueOf(kCurveKinds, c.at("kind").get<std::string>()),
                                 package::WholeNumbers(c.at("points")), c.at("radius").get<double>(),
                                 c.at("construction").get<bool>(), c.at("fixed").get<bool>(),
                                 c.at("sourceBody").get<std::string>(), c.at("sourceEdge").get<std::string>(),
                                 c.value("centerline", false)});
        if (const auto e = c.find("equation"); e != c.end()) {
            sketch.curves.back().equation = {ValueOf(kEquationKinds, e->at("kind").get<std::string>()),
                                             e->at("first").get<std::string>(), e->at("second").get<std::string>(),
                                             e->at("from").get<std::string>(), e->at("to").get<std::string>()};
        }
    }
    for (const auto& c : j.at("constraints")) {
        sketch.constraints.push_back({package::WholeNumber(c.at("id")),
                                      ValueOf(kConstraintKinds, c.at("kind").get<std::string>()),
                                      package::WholeNumbers(c.at("points")),
                                      package::WholeNumbers(c.at("curves")), c.at("value").get<double>(),
                                      c.at("flipped").get<bool>(), c.value("formula", std::string()),
                                      c.value("driven", false)});
        if (c.contains("place")) {
            sketch.constraints.back().placed = true;
            sketch.constraints.back().place = {c.at("place").at(0).get<double>(), c.at("place").at(1).get<double>()};
        }
    }
    for (const auto& i : j.value("images", json::array())) {
        auto data = DecodeBase64(i.at("data").get_ref<const std::string&>());
        if (!data) {
            throw std::runtime_error("a picture cannot be read");
        }
        sketch.images.push_back({package::WholeNumber(i.at("id")), package::WholeNumber(i.at("line")), i.at("name").get<std::string>(),
                                 std::make_shared<const std::string>(std::move(*data)), i.at("aspect").get<double>(),
                                 i.at("opacity").get<double>()});
    }
    for (const auto& t : j.value("texts", json::array())) {
        SketchText text{package::WholeNumber(t.at("id")), package::WholeNumber(t.at("anchor")), t.at("text").get<std::string>(),
                        t.at("font").get<std::string>(), t.at("height").get<double>(),
                        t.at("angle").get<double>(), {}};
        for (const auto& c : t.at("outlines")) {
            kernel::ProfileCurve curve;
            curve.kind = ValueOf(kCurveKinds, c.at("kind").get<std::string>());
            for (const auto& p : c.at("points")) {
                curve.points.push_back({p.at(0).get<double>(), p.at(1).get<double>()});
            }
            text.outlines.push_back(std::move(curve));
        }
        sketch.texts.push_back(std::move(text));
    }
    return sketch;
}

std::string SerializeSketch(const SketchData& sketch) {
    return ToJson(sketch).dump();
}

kernel::Result<SketchData> ParseSketch(std::string_view text) {
    using Out = kernel::Result<SketchData>;
    try {
        return Out::Success(SketchFrom(json::parse(text)));
    } catch (const std::exception& ex) {
        return Out::Failure(std::string("The sketch is damaged: ") + ex.what());
    }
}

std::string SerializeSpaceSketch(const SpaceSketch& sketch) {
    return ToJson(sketch).dump();
}

kernel::Result<SpaceSketch> ParseSpaceSketch(std::string_view text) {
    using Out = kernel::Result<SpaceSketch>;
    try {
        auto sketch = SpaceSketchFrom(json::parse(text));
        auto damage = CheckSpaceSketch(sketch);
        return damage.empty() ? Out::Success(std::move(sketch)) : Out::Failure(std::move(damage));
    } catch (const std::exception& ex) {
        return Out::Failure(std::string("The 3D sketch is damaged: ") + ex.what());
    }
}

} // namespace spark3d::document
