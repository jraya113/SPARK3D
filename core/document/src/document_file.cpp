#include "spark3d/document/document_file.hpp"

#include "base64.hpp"

#include "spark3d/document/component.hpp"
#include "spark3d/generators/library.hpp"

#include <nlohmann/json.hpp>

#include <array>
#include <cmath>
#include <fstream>
#include <iterator>
#include <memory>
#include <optional>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace spark3d::document {

namespace {

using nlohmann::json;

constexpr const char* kFormatName = "SPARK3D document";

template <typename Enum>
struct NamedValue {
    Enum value;
    const char* name;
};

// These names are in saved files. Add new ones, but never change or reuse an existing one.
constexpr std::array kFeatureTypes{
    NamedValue{FeatureType::Box, "Box"},
    NamedValue{FeatureType::Cylinder, "Cylinder"},
    NamedValue{FeatureType::Sphere, "Sphere"},
    NamedValue{FeatureType::Cone, "Cone"},
    NamedValue{FeatureType::Torus, "Torus"},
    NamedValue{FeatureType::ExtrudeRect, "ExtrudeRect"},
    NamedValue{FeatureType::ExtrudeCircle, "ExtrudeCircle"},
    NamedValue{FeatureType::ExtrudePolygon, "ExtrudePolygon"},
    NamedValue{FeatureType::RevolveRect, "RevolveRect"},
    NamedValue{FeatureType::LoftCircles, "LoftCircles"},
    NamedValue{FeatureType::Boolean, "Boolean"},
    NamedValue{FeatureType::Fillet, "Fillet"},
    NamedValue{FeatureType::Chamfer, "Chamfer"},
    NamedValue{FeatureType::PushPullFace, "PushPullFace"},
    NamedValue{FeatureType::Shell, "Shell"},
    NamedValue{FeatureType::DeleteFaces, "DeleteFaces"},
    NamedValue{FeatureType::OffsetFace, "OffsetFace"},
    NamedValue{FeatureType::MoveFace, "MoveFace"},
    NamedValue{FeatureType::RotateFace, "RotateFace"},
    NamedValue{FeatureType::Hole, "Hole"},
    NamedValue{FeatureType::Thread, "Thread"},
    NamedValue{FeatureType::Rib, "Rib"},
    NamedValue{FeatureType::Draft, "Draft"},
    NamedValue{FeatureType::Sweep, "Sweep"},
    NamedValue{FeatureType::PatternRectangular, "PatternRectangular"},
    NamedValue{FeatureType::PatternCircular, "PatternCircular"},
    NamedValue{FeatureType::Mirror, "Mirror"},
    NamedValue{FeatureType::WorkPlane, "WorkPlane"},
    NamedValue{FeatureType::WorkAxis, "WorkAxis"},
    NamedValue{FeatureType::WorkPoint, "WorkPoint"},
    NamedValue{FeatureType::Fastener, "Fastener"},
    NamedValue{FeatureType::Mate, "Mate"},
    NamedValue{FeatureType::Joint, "Joint"},
    NamedValue{FeatureType::SheetMetalFace, "SheetMetalFace"},
    NamedValue{FeatureType::SheetMetalFlange, "SheetMetalFlange"},
    NamedValue{FeatureType::SheetMetalHem, "SheetMetalHem"},
    NamedValue{FeatureType::BoundaryPatch, "BoundaryPatch"},
    NamedValue{FeatureType::LoftSurface, "LoftSurface"},
    NamedValue{FeatureType::ExtendSurface, "ExtendSurface"},
    NamedValue{FeatureType::TrimSurface, "TrimSurface"},
    NamedValue{FeatureType::StitchSurfaces, "StitchSurfaces"},
    NamedValue{FeatureType::ThickenFace, "ThickenFace"},
    NamedValue{FeatureType::ImportedBody, "ImportedBody"},
    NamedValue{FeatureType::Sketch, "Sketch"},
    NamedValue{FeatureType::ExtrudeSketch, "ExtrudeSketch"},
    NamedValue{FeatureType::RevolveSketch, "RevolveSketch"},
    NamedValue{FeatureType::SweepSketch, "SweepSketch"},
    NamedValue{FeatureType::LoftSketch, "LoftSketch"},
    NamedValue{FeatureType::RibSketch, "RibSketch"},
    NamedValue{FeatureType::CombineBodies, "CombineBodies"},
    NamedValue{FeatureType::SplitBody, "SplitBody"},
    NamedValue{FeatureType::MoveBody, "MoveBody"},
    NamedValue{FeatureType::ScaleBody, "ScaleBody"},
    NamedValue{FeatureType::PatternSketch, "PatternSketch"},
    NamedValue{FeatureType::PatternPath, "PatternPath"},
    NamedValue{FeatureType::Coil, "Coil"},
    NamedValue{FeatureType::Emboss, "Emboss"},
    NamedValue{FeatureType::Component, "Component"},
    NamedValue{FeatureType::GearPair, "GearPair"},
    NamedValue{FeatureType::Shaft, "Shaft"},
    NamedValue{FeatureType::Spring, "Spring"},
    NamedValue{FeatureType::Bearing, "Bearing"},
    NamedValue{FeatureType::BoltedJoint, "BoltedJoint"},
    NamedValue{FeatureType::Frame, "Frame"},
    NamedValue{FeatureType::TrimMember, "TrimMember"},
    NamedValue{FeatureType::EndCap, "EndCap"},
    NamedValue{FeatureType::Gusset, "Gusset"},
    NamedValue{FeatureType::Pipe, "Pipe"},
    NamedValue{FeatureType::Harness, "Harness"},
    NamedValue{FeatureType::MoldSplit, "MoldSplit"},
    NamedValue{FeatureType::Constraint, "Constraint"},
    NamedValue{FeatureType::SheetMetalContour, "SheetMetalContour"},
    NamedValue{FeatureType::SheetMetalFold, "SheetMetalFold"},
    NamedValue{FeatureType::SheetMetalRip, "SheetMetalRip"},
    NamedValue{FeatureType::SheetMetalCorner, "SheetMetalCorner"},
    NamedValue{FeatureType::SheetMetalConvert, "SheetMetalConvert"},
    NamedValue{FeatureType::SheetMetalUnfold, "SheetMetalUnfold"},
    NamedValue{FeatureType::SheetMetalRefold, "SheetMetalRefold"},
    NamedValue{FeatureType::SheetMetalPunch, "SheetMetalPunch"},
    NamedValue{FeatureType::SheetMetalRoll, "SheetMetalRoll"},
    NamedValue{FeatureType::SheetMetalLoft, "SheetMetalLoft"},
    NamedValue{FeatureType::Freeform, "Freeform"},
    NamedValue{FeatureType::OffsetSurface, "OffsetSurface"},
    NamedValue{FeatureType::RuledSurface, "RuledSurface"},
    NamedValue{FeatureType::ExtendEdges, "ExtendEdges"},
    NamedValue{FeatureType::ReplaceFace, "ReplaceFace"},
    NamedValue{FeatureType::RocketNose, "RocketNose"},
    NamedValue{FeatureType::RocketTube, "RocketTube"},
    NamedValue{FeatureType::RocketTransition, "RocketTransition"},
    NamedValue{FeatureType::RocketFins, "RocketFins"},
    NamedValue{FeatureType::RocketMotorMount, "RocketMotorMount"},
    NamedValue{FeatureType::RocketLug, "RocketLug"},
    NamedValue{FeatureType::RocketLoad, "RocketLoad"},
};

constexpr std::array kBooleanOps{
    NamedValue{kernel::BooleanOp::Fuse, "Fuse"},
    NamedValue{kernel::BooleanOp::Cut, "Cut"},
    NamedValue{kernel::BooleanOp::Common, "Common"},
};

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

template <typename Table, typename Enum>
const char* NameOf(const Table& table, Enum value) {
    for (const auto& entry : table) {
        if (entry.value == value) {
            return entry.name;
        }
    }
    throw std::runtime_error("the document has a feature that cannot be saved");
}

template <typename Table>
auto ValueOf(const Table& table, const std::string& name) {
    for (const auto& entry : table) {
        if (name == entry.name) {
            return entry.value;
        }
    }
    throw std::runtime_error("unknown kind \"" + name + "\"");
}

double Finite(double value) {
    if (!std::isfinite(value)) {
        throw std::runtime_error("the document has a value that is not a number");
    }
    return value;
}

json ToJson(const kernel::Vec3& v) {
    return json::array({Finite(v.x), Finite(v.y), Finite(v.z)});
}

kernel::Vec3 Vec3From(const json& j) {
    return {j.at(0).get<double>(), j.at(1).get<double>(), j.at(2).get<double>()};
}

json ToJson(const SketchData& sketch) {
    json j;
    j["nextId"] = sketch.nextId;
    j["points"] = json::array();
    for (const auto& p : sketch.points) {
        j["points"].push_back(
            {{"id", p.id}, {"at", json::array({Finite(p.at.u), Finite(p.at.v)})}, {"fixed", p.fixed}});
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

json ToJson(const freeform::Cage& cage) {
    json points = json::array();
    for (const auto& p : cage.points) {
        points.push_back(json::array({Finite(p.x), Finite(p.y), Finite(p.z)}));
    }
    return {{"points", points}, {"faces", cage.faces}, {"creases", cage.creases}};
}

freeform::Cage CageFrom(const json& j) {
    freeform::Cage cage;
    for (const auto& p : j.at("points")) {
        cage.points.push_back({p.at(0).get<double>(), p.at(1).get<double>(), p.at(2).get<double>()});
    }
    cage.faces = j.at("faces").get<std::vector<std::vector<int>>>();
    for (const auto& c : j.value("creases", json::array())) {
        cage.creases.push_back(freeform::EdgeOf(c.at(0).get<int>(), c.at(1).get<int>()));
    }
    std::sort(cage.creases.begin(), cage.creases.end());
    return cage;
}

SketchData SketchFrom(const json& j) {
    SketchData sketch;
    sketch.nextId = j.at("nextId").get<int>();
    for (const auto& p : j.at("points")) {
        sketch.points.push_back({p.at("id").get<int>(),
                                 {p.at("at").at(0).get<double>(), p.at("at").at(1).get<double>()},
                                 p.at("fixed").get<bool>()});
    }
    for (const auto& c : j.at("curves")) {
        sketch.curves.push_back({c.at("id").get<int>(), ValueOf(kCurveKinds, c.at("kind").get<std::string>()),
                                 c.at("points").get<std::vector<int>>(), c.at("radius").get<double>(),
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
        sketch.constraints.push_back({c.at("id").get<int>(),
                                      ValueOf(kConstraintKinds, c.at("kind").get<std::string>()),
                                      c.at("points").get<std::vector<int>>(),
                                      c.at("curves").get<std::vector<int>>(), c.at("value").get<double>(),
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
        sketch.images.push_back({i.at("id").get<int>(), i.at("line").get<int>(), i.at("name").get<std::string>(),
                                 std::make_shared<const std::string>(std::move(*data)), i.at("aspect").get<double>(),
                                 i.at("opacity").get<double>()});
    }
    for (const auto& t : j.value("texts", json::array())) {
        SketchText text{t.at("id").get<int>(), t.at("anchor").get<int>(), t.at("text").get<std::string>(),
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

json ToJson(const FeatureNode& f) {
    json j;
    j["id"] = f.id;
    j["name"] = f.name;
    j["type"] = NameOf(kFeatureTypes, f.type);
    j["outputBody"] = f.outputBodyId;
    j["targetBody"] = f.targetBodyId;
    j["targetFace"] = f.targetFaceId;
    j["targetFaces"] = f.targetFaceIds;
    j["targetEdges"] = f.targetEdgeIds;
    j["toolBody"] = f.toolBodyId;
    j["toolBodies"] = f.toolBodyIds;
    j["toolFace"] = f.toolFaceId;
    j["reference"] = f.referenceFeatureId;
    if (!f.referenceFeatureIds.empty()) {
        j["references"] = f.referenceFeatureIds;
    }
    j["boolean"] = NameOf(kBooleanOps, f.booleanOp);
    j["origin"] = ToJson(f.origin);
    j["direction"] = ToJson(f.direction);
    j["plane"] = {{"origin", ToJson(f.plane.origin)},
                  {"normal", ToJson(f.plane.normal)},
                  {"xDir", ToJson(f.plane.xDir)}};
    j["polygon"] = json::array();
    for (const auto& p : f.polygon) {
        j["polygon"].push_back(json::array({Finite(p.u), Finite(p.v)}));
    }
    j["parameters"] = json::object();
    for (const auto& [name, value] : f.parameters) {
        j["parameters"][name] = Finite(value);
    }
    j["suppressed"] = f.suppressed;
    if (!f.formulas.empty()) {
        j["formulas"] = f.formulas;
    }
    if (!f.suppressedWith.empty()) {
        j["suppressedWith"] = f.suppressedWith;
    }
    if (f.rolledBack) {
        j["rolledBack"] = true;
    }
    if (!f.error.empty()) {
        j["error"] = f.error; // Tells a later load that this feature was already failing.
    }
    if (f.importedBrep) {
        j["brep"] = *f.importedBrep;
    }
    if (!f.componentFile.empty()) {
        j["component"] = f.componentFile;
    }
    if (f.cage) {
        j["cage"] = ToJson(*f.cage);
    }
    if (f.sketch) {
        j["sketch"] = ToJson(*f.sketch);
    }
    return j;
}

FeatureNode FeatureFrom(const json& j) {
    FeatureNode f;
    f.id = j.at("id").get<std::string>();
    f.name = j.at("name").get<std::string>();
    f.type = ValueOf(kFeatureTypes, j.at("type").get<std::string>());
    f.outputBodyId = j.at("outputBody").get<std::string>();
    f.targetBodyId = j.at("targetBody").get<std::string>();
    f.targetFaceId = j.at("targetFace").get<std::string>();
    f.targetFaceIds = j.at("targetFaces").get<std::vector<std::string>>();
    f.targetEdgeIds = j.at("targetEdges").get<std::vector<std::string>>();
    f.toolBodyId = j.at("toolBody").get<std::string>();
    f.toolBodyIds = j.at("toolBodies").get<std::vector<std::string>>();
    f.toolFaceId = j.at("toolFace").get<std::string>();
    f.referenceFeatureId = j.at("reference").get<std::string>();
    f.referenceFeatureIds = j.value("references", std::vector<std::string>());
    f.booleanOp = ValueOf(kBooleanOps, j.at("boolean").get<std::string>());
    f.origin = Vec3From(j.at("origin"));
    f.direction = Vec3From(j.at("direction"));
    const json& plane = j.at("plane");
    f.plane = {Vec3From(plane.at("origin")), Vec3From(plane.at("normal")), Vec3From(plane.at("xDir"))};
    for (const auto& p : j.at("polygon")) {
        f.polygon.push_back({p.at(0).get<double>(), p.at(1).get<double>()});
    }
    f.parameters = j.at("parameters").get<std::map<std::string, double>>();
    f.suppressed = j.at("suppressed").get<bool>();
    f.formulas = j.value("formulas", std::map<std::string, std::string>());
    f.suppressedWith = j.value("suppressedWith", std::string());
    f.rolledBack = j.value("rolledBack", false);
    f.error = j.value("error", std::string());
    if (const auto brep = j.find("brep"); brep != j.end()) {
        f.importedBrep = std::make_shared<const std::string>(brep->get<std::string>());
    }
    f.componentFile = j.value("component", std::string());
    if (const auto cage = j.find("cage"); cage != j.end()) {
        f.cage = std::make_shared<const freeform::Cage>(CageFrom(*cage));
    }
    if (const auto sketch = j.find("sketch"); sketch != j.end()) {
        f.sketch = std::make_shared<const SketchData>(SketchFrom(*sketch));
    }
    return f;
}

} // namespace

kernel::Result<std::string> SerializeDocument(const DocumentState& state) {
    using Out = kernel::Result<std::string>;
    try {
        json j;
        j["format"] = kFormatName;
        j["version"] = kDocumentFileVersion;
        j["nextFeature"] = state.nextFeatureNum;
        j["nextBody"] = state.nextBodyNum;
        j["features"] = json::array();
        for (const auto& f : state.features) {
            j["features"].push_back(ToJson(f));
        }
        j["parameters"] = state.parameterExpressions;
        j["boundaryGroups"] = json::array();
        for (const auto& g : state.boundaryGroups) {
            j["boundaryGroups"].push_back({{"name", g.groupName}, {"body", g.bodyId}, {"faces", g.faceIds}});
        }
        j["bodyVolumes"] = json::object();
        for (const auto& [body, volume] : state.bodyVolumes) {
            j["bodyVolumes"][body] = Finite(volume);
        }
        if (!state.configurations.rows.empty()) {
            json rows = json::array();
            for (const auto& row : state.configurations.rows) {
                rows.push_back({{"name", row.name}, {"parameters", row.parameters}, {"suppressed", row.suppressed}});
            }
            j["configurations"] = {{"parameters", state.configurations.parameters},
                                   {"features", state.configurations.features},
                                   {"active", state.configurations.active},
                                   {"rows", rows}};
        }
        for (const auto& rule : state.rules) {
            j["rules"].push_back({{"name", rule.name}, {"text", rule.text}, {"enabled", rule.enabled}});
        }
        if (!state.records.empty()) {
            j["records"] = state.records;
        }
        for (const auto& action : state.animation.actions) {
            j["animation"].push_back({{"kind", static_cast<int>(action.kind)}, {"target", action.target}, {"from", action.from}, {"to", action.to}, {"start", action.start}, {"end", action.end}, {"smooth", action.smooth}});
        }
        j["properties"] = state.properties;
        return Out::Success(j.dump(1));
    } catch (const std::exception& ex) {
        return Out::Failure(std::string("Cannot save: ") + ex.what());
    }
}

kernel::Result<DocumentState> ParseDocument(std::string_view text) {
    using Out = kernel::Result<DocumentState>;
    const json j = json::parse(text, nullptr, false);
    if (!j.is_object() || j.value("format", json()) != kFormatName) {
        return Out::Failure("This file is not a SPARK3D document");
    }
    try {
        const int version = j.at("version").get<int>();
        if (version > kDocumentFileVersion) {
            return Out::Failure("This document was saved by a newer version of SPARK3D");
        }
        if (version < 1) {
            return Out::Failure("This document has an unknown version");
        }
        DocumentState state;
        state.nextFeatureNum = j.at("nextFeature").get<int>();
        state.nextBodyNum = j.at("nextBody").get<int>();
        for (const auto& f : j.at("features")) {
            state.features.push_back(FeatureFrom(f));
        }
        state.parameterExpressions = j.at("parameters").get<std::map<std::string, std::string>>();
        for (const auto& g : j.at("boundaryGroups")) {
            state.boundaryGroups.push_back({g.at("name").get<std::string>(), g.at("body").get<std::string>(),
                                            g.at("faces").get<std::vector<std::string>>()});
        }
        state.bodyVolumes = j.at("bodyVolumes").get<std::map<std::string, double>>();
        if (const auto table = j.find("configurations"); table != j.end()) {
            auto& to = state.configurations;
            to.parameters = table->at("parameters").get<std::vector<std::string>>();
            to.features = table->at("features").get<std::vector<std::string>>();
            to.active = table->at("active").get<std::string>();
            for (const auto& row : table->at("rows")) {
                auto& read = to.rows.emplace_back();
                read.name = row.at("name").get<std::string>();
                const auto formulas = row.at("parameters").get<std::map<std::string, std::string>>();
                const auto suppressed = row.at("suppressed").get<std::map<std::string, bool>>();
                for (const auto& name : to.parameters) {
                    read.parameters[name] = formulas.at(name);
                }
                for (const auto& id : to.features) {
                    read.suppressed[id] = suppressed.at(id);
                }
            }
        }
        if (const auto rules = j.find("rules"); rules != j.end()) {
            for (const auto& rule : *rules) {
                state.rules.push_back({rule.at("name").get<std::string>(), rule.at("text").get<std::string>(),
                                       rule.at("enabled").get<bool>()});
            }
        }
        if (const auto records = j.find("records"); records != j.end()) {
            state.records = records->get<std::map<std::string, std::string>>();
        }
        if (const auto actions = j.find("animation"); actions != j.end()) {
            for (const auto& action : *actions) {
                const int kind = action.at("kind").get<int>();
                if (kind < 0 || kind > static_cast<int>(AnimationAction::Kind::ExplodeView)) {
                    continue; // From a newer version
                }
                state.animation.actions.push_back({static_cast<AnimationAction::Kind>(kind), action.at("target").get<std::string>(),
                                                   action.at("from").get<double>(), action.at("to").get<double>(), action.at("start").get<double>(),
                                                   action.at("end").get<double>(), action.at("smooth").get<bool>()});
            }
        }
        state.properties = j.at("properties").get<std::map<std::string, std::string>>();
        return Out::Success(std::move(state));
    } catch (const std::exception& ex) {
        return Out::Failure(std::string("The document is damaged: ") + ex.what());
    }
}

std::string FeatureTypeName(FeatureType type) {
    return NameOf(kFeatureTypes, type);
}

std::vector<FeatureType> FeatureTypes() {
    std::vector<FeatureType> types;
    for (const auto& entry : kFeatureTypes) {
        types.push_back(entry.value);
    }
    return types;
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

std::string SerializeCage(const freeform::Cage& cage) {
    return ToJson(cage).dump();
}

kernel::Result<freeform::Cage> ParseCage(std::string_view text) {
    using Out = kernel::Result<freeform::Cage>;
    try {
        return Out::Success(CageFrom(json::parse(text)));
    } catch (const std::exception& ex) {
        return Out::Failure(std::string("The form is damaged: ") + ex.what());
    }
}

kernel::Result<bool> SaveDocument(const DocumentState& state, const std::filesystem::path& path) {
    using Out = kernel::Result<bool>;
    DocumentState written = state;
    const auto folder = std::filesystem::absolute(path).parent_path();
    for (auto& f : written.features) {
        if (!f.componentFile.empty() && !generators::IsLibraryKey(f.componentFile)) {
            // Parts next to the assembly can move to another folder or computer together with it.
            std::error_code failed;
            const auto relative = std::filesystem::proximate(ComponentPath(f.componentFile), folder, failed);
            if (!failed) {
                const auto name = relative.generic_u8string();
                f.componentFile.assign(name.begin(), name.end());
            }
        }
    }
    const auto text = SerializeDocument(written);
    if (!text) {
        return Out::Failure(text.error);
    }
    std::filesystem::path temporary = path;
    temporary += ".tmp";
    std::error_code ignored;
    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        file.write(text.value.data(), static_cast<std::streamsize>(text.value.size()));
        file.close();
        if (!file) {
            std::filesystem::remove(temporary, ignored);
            return Out::Failure("Cannot write to this folder. The document was not saved");
        }
    }
    std::error_code failed;
    std::filesystem::rename(temporary, path, failed);
    if (failed) {
        std::filesystem::remove(temporary, ignored);
        return Out::Failure("Cannot replace the file. The document was not saved: " + failed.message());
    }
    return Out::Success(true);
}

kernel::Result<DocumentState> LoadDocument(const std::filesystem::path& path, ComponentLibrary* library) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        return kernel::Result<DocumentState>::Failure("Cannot open the file");
    }
    const std::string text{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    if (file.bad()) {
        return kernel::Result<DocumentState>::Failure("Cannot read the file");
    }
    auto state = ParseDocument(text);
    if (!state) {
        return state;
    }
    ComponentLibrary own;
    const auto folder = std::filesystem::absolute(path).parent_path();
    for (auto& f : state.value.features) {
        if (f.type == FeatureType::Component) {
            if (!generators::IsLibraryKey(f.componentFile)) {
                f.componentFile = ComponentFileName(folder / ComponentPath(f.componentFile));
            }
            f.component = (library ? *library : own).Load(f.componentFile);
        }
    }
    return state;
}

} // namespace spark3d::document
