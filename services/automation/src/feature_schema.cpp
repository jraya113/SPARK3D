#include "feature_schema.hpp"

#include "feature_choices.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/space_sketch.hpp"
#include "spark3d/generators/harness_plan.hpp"
#include "spark3d/package/json_numbers.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::services::automation {

using namespace document;

namespace {

std::string Lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

std::optional<std::size_t> IndexOf(const Names& names, const std::string& name) {
    for (std::size_t i = 0; i < names.size(); ++i) {
        if (Lower(names[i]) == Lower(name)) {
            return i;
        }
    }
    return std::nullopt;
}

const Names kOperations{"Fuse", "Cut", "Common"};

std::string TextIn(const json& value, const std::string& what) {
    if (!value.is_string()) {
        throw ApiError(what + " must be a text");
    }
    return value.get<std::string>();
}

Names TextsIn(const json& value, const std::string& what) {
    if (value.is_string()) {
        return {value.get<std::string>()};
    }
    if (!value.is_array()) {
        throw ApiError(what + " must be a list of texts");
    }
    Names texts;
    for (const auto& item : value) {
        texts.push_back(TextIn(item, what));
    }
    return texts;
}

double PlainNumber(const json& value, const std::string& what) {
    if (!value.is_number() || !std::isfinite(value.get<double>())) {
        throw ApiError(what + " must be a number");
    }
    return value.get<double>();
}

FeatureType TypeIn(const std::string& name) {
    Names all;
    for (const auto type : FeatureTypes()) {
        const std::string candidate = FeatureTypeName(type);
        if (Lower(candidate) == Lower(name)) {
            return type;
        }
        all.push_back(candidate);
    }
    throw ApiError("There is no kind of feature called '" + name + "'. Choose one of these: " + Joined(all));
}

void SetParameterIn(FeatureNode& f, const std::string& name, const json& value, const ICommandSession& session) {
    f.formulas.erase(name);
    if (value.is_null()) {
        f.parameters.erase(name);
        return;
    }
    if (value.is_boolean()) {
        f.parameters[name] = value.get<bool>() ? 1.0 : 0.0;
        return;
    }
    if (value.is_string()) {
        const auto text = value.get<std::string>();
        if (name == param::kAxisLine && (Lower(text) == "u" || Lower(text) == "v")) {
            f.parameters[name] = Lower(text) == "u" ? kSketchAxisU : kSketchAxisV;
            return;
        }
        if (const auto choices = ChoicesOf(f.type, name); !choices.empty()) {
            const auto index = IndexOf(choices, text);
            if (!index) {
                throw ApiError(name + " must be one of these: " + Joined(choices));
            }
            f.parameters[name] = static_cast<double>(*index);
            return;
        }
    }
    const auto number = ReadNumber(value, name, session);
    f.parameters[name] = number.value;
    if (!number.formula.empty()) {
        f.formulas[name] = number.formula;
    }
}

} // namespace

double Tidy(double value) {
    if (!std::isfinite(value) || std::abs(value) < 1e-9) {
        return 0.0;
    }
    const double scale = std::pow(10.0, 9.0 - std::floor(std::log10(std::abs(value))));
    return std::round(value * scale) / scale;
}

kernel::Vec3 VectorIn(const json& value, const std::string& what) {
    if (!value.is_array() || value.size() != 3) {
        throw ApiError(what + " must be a list of three numbers");
    }
    return {PlainNumber(value[0], what), PlainNumber(value[1], what), PlainNumber(value[2], what)};
}

kernel::Plane3 PlaneFrom(const json& arguments) {
    kernel::Plane3 plane;
    if (arguments.contains("normal")) {
        plane.normal = VectorIn(arguments["normal"], "normal");
        const auto& n = plane.normal;
        const double length = std::hypot(n.x, n.y, n.z);
        if (length < 1e-9) {
            throw ApiError("normal must have a length");
        }
        plane.normal = {n.x / length, n.y / length, n.z / length};
        // Any direction across the normal will do.
        plane.xDir = std::abs(n.z) > 0.9 * length ? kernel::Vec3{plane.normal.z, 0.0, -plane.normal.x} : kernel::Vec3{-plane.normal.y, plane.normal.x, 0.0};
        if (arguments.contains("origin")) {
            plane.origin = VectorIn(arguments["origin"], "origin");
        }
        return plane;
    }
    const std::string name = arguments.value("plane", std::string());
    const double offset = arguments.contains("offset") ? PlainNumber(arguments["offset"], "offset") : 0.0;
    if (name == "XY") {
        return {{0.0, 0.0, offset}, {0.0, 0.0, 1.0}, {1.0, 0.0, 0.0}};
    }
    if (name == "XZ") {
        return {{0.0, offset, 0.0}, {0.0, 1.0, 0.0}, {1.0, 0.0, 0.0}};
    }
    if (name == "YZ") {
        return {{offset, 0.0, 0.0}, {1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}};
    }
    throw ApiError("Give plane as XY, XZ or YZ, or a normal");
}

json ToJson(const kernel::Vec3& v) {
    return json::array({Tidy(v.x), Tidy(v.y), Tidy(v.z)});
}

json FrameToJson(const kernel::Plane3& plane) {
    return {{"origin", ToJson(plane.origin)}, {"normal", ToJson(plane.normal)}, {"xDirection", ToJson(plane.xDir)}};
}

kernel::Vec2 OnPlane(const kernel::Vec3& p, const kernel::Plane3& plane) {
    const auto& n = plane.normal;
    const auto& x = plane.xDir;
    const kernel::Vec3 y{n.y * x.z - n.z * x.y, n.z * x.x - n.x * x.z, n.x * x.y - n.y * x.x};
    const kernel::Vec3 d{p.x - plane.origin.x, p.y - plane.origin.y, p.z - plane.origin.z};
    return {d.x * x.x + d.y * x.y + d.z * x.z, d.x * y.x + d.y * y.y + d.z * y.z};
}

NumberOrFormula ReadNumber(const json& value, const std::string& what, const ICommandSession& session) {
    if (!value.is_string()) {
        return {PlainNumber(value, what), {}};
    }
    const auto formula = value.get<std::string>();
    const auto result = session.EvaluateFormula(formula);
    if (!result) {
        throw ApiError(what + ": " + result.error);
    }
    return {result.value, formula};
}

std::string FindBody(const std::string& name, const ICommandSession& session) {
    const auto bodies = session.ListBodies();
    if (std::any_of(bodies.begin(), bodies.end(), [&](const auto& b) { return b.id == name; })) {
        return name;
    }
    for (const auto& f : session.ListFeatures()) {
        if (f.name == name || f.id == name) {
            const std::string id = f.outputBodyId.empty() ? f.targetBodyId : f.outputBodyId;
            if (std::any_of(bodies.begin(), bodies.end(), [&](const auto& b) { return b.id == id; })) {
                return id;
            }
        }
    }
    throw ApiError("There is no body called '" + name + "'");
}

std::string FindFeature(const std::string& name, const ICommandSession& session) {
    const auto features = session.ListFeatures();
    for (const auto& f : features) {
        if (f.id == name) {
            return f.id;
        }
    }
    std::string found;
    for (const auto& f : features) {
        if (f.name == name) {
            if (!found.empty()) {
                throw ApiError("Several features are called '" + name + "'. Use the ID of one of them");
            }
            found = f.id;
        }
    }
    if (found.empty()) {
        throw ApiError("There is no feature called '" + name + "'");
    }
    return found;
}

std::string FindFace(const std::string& body, const std::string& name, const ICommandSession& session) {
    struct Side {
        const char* name;
        kernel::Vec3 normal;
    };
    constexpr std::array kSides{Side{"top", {0, 0, 1}}, Side{"bottom", {0, 0, -1}}, Side{"back", {0, 1, 0}},
                                Side{"front", {0, -1, 0}}, Side{"right", {1, 0, 0}}, Side{"left", {-1, 0, 0}}};
    const auto side = std::find_if(kSides.begin(), kSides.end(), [&](const auto& s) { return Lower(name) == s.name; });
    if (side == kSides.end()) {
        return name;
    }
    const auto along = [&](const kernel::Vec3& v) { return v.x * side->normal.x + v.y * side->normal.y + v.z * side->normal.z; };
    // The outermost one, and of several at the same height the largest.
    const FaceRef* best = nullptr;
    const auto faces = session.ListFaces(body);
    for (const auto& face : faces) {
        if (face.info.surfaceType != kernel::FaceSurfaceType::Plane || along(face.info.normal) < 0.999) {
            continue;
        }
        const double ahead = best ? along(face.info.centroid) - along(best->info.centroid) : 1.0;
        if (ahead > 1e-6 || (ahead > -1e-6 && face.info.area > best->info.area)) {
            best = &face;
        }
    }
    if (!best) {
        throw ApiError("The body '" + body + "' has no flat face at the " + side->name);
    }
    return best->id;
}

namespace {

/// A place that a route connects: the ID of a face or edge of any body, or a body and a side such as "body_1/top".
std::string FindPlace(const std::string& name, const ICommandSession& session) {
    const auto slash = name.find('/');
    if (slash == std::string::npos) {
        throw ApiError("'" + name + "' does not say which body it is on. Use an ID such as body_1/face/2, or body_1/top");
    }
    const std::string rest = name.substr(slash + 1);
    const std::string body = FindBody(name.substr(0, slash), session);
    const std::string face = FindFace(body, rest, session);
    return face == rest ? body + "/" + rest : face;
}

} // namespace

json FeatureToJson(const FeatureNode& f, bool withGeometry) {
    json j{{"id", f.id}, {"type", FeatureTypeName(f.type)}};
    const auto text = [&](const char* key, const std::string& value) {
        if (!value.empty()) {
            j[key] = value;
        }
    };
    const auto list = [&](const char* key, const Names& values) {
        if (!values.empty()) {
            j[key] = values;
        }
    };
    text("name", f.name);
    text("body", f.targetBodyId);
    text("face", f.targetFaceId);
    list("faces", f.targetFaceIds);
    list("edges", f.targetEdgeIds);
    text("toolBody", f.toolBodyId);
    list("toolBodies", f.toolBodyIds);
    text("toolFace", f.toolFaceId);
    list("toolEdges", f.toolEdgeIds);
    list("references", f.referenceFeatureIds);
    const std::string uses = " " + std::string(TextOf(f.type).uses) + " ";
    const auto usesField = [&](const char* field) { return uses.find(" " + std::string(field) + " ") != std::string::npos; };
    text("text", f.text);
    text(usesField("sketch") ? "sketch" : "reference", f.referenceFeatureId);
    if (usesField("operation") && (!f.targetBodyId.empty() || f.booleanOp != kernel::BooleanOp::Fuse)) {
        j["operation"] = kOperations.at(static_cast<std::size_t>(f.booleanOp));
    }
    if (usesField("origin")) {
        j["origin"] = ToJson(f.origin);
    }
    if (usesField("direction")) {
        j["direction"] = ToJson(f.direction);
    }
    if (usesField("frame")) {
        j["frame"] = FrameToJson(f.plane);
    }
    if (usesField("polygon")) {
        for (const auto& p : f.polygon) {
            j["polygon"].push_back({Tidy(p.u), Tidy(p.v)});
        }
    }
    for (const auto& [name, value] : f.parameters) {
        const auto choices = ChoicesOf(f.type, name);
        const auto index = static_cast<std::size_t>(std::max(0.0, value));
        if (const auto formula = f.formulas.find(name); formula != f.formulas.end()) {
            j[name] = formula->second;
        } else if (index < choices.size()) {
            j[name] = choices[index];
        } else if (IsSwitch(name)) {
            j[name] = value != 0.0;
        } else if (name == param::kAxisLine && value <= 0.0) {
            j[name] = value == kSketchAxisU ? "U" : "V";
        } else {
            j[name] = Tidy(value);
        }
    }
    for (const auto& row : f.law) {
        j["law"].push_back({row.at, row.scale, row.twistDegrees});
    }
    if (!f.matchedPlaces.empty()) {
        j["match"] = f.matchedPlaces;
    }
    for (const auto& move : f.pointMoves) {
        j["moves"].push_back({move.row, move.column, Tidy(move.offset.x), Tidy(move.offset.y), Tidy(move.offset.z)});
    }
    for (const auto& place : f.places) {
        j["places"].push_back({Tidy(place.x), Tidy(place.y), Tidy(place.z)});
    }
    if (withGeometry && f.sketch) {
        j["geometry"] = json::parse(SerializeSketch(*f.sketch));
    }
    if (withGeometry && f.space) {
        j["space"] = json::parse(SerializeSpaceSketch(*f.space));
    }
    if (f.layup) {
        j["plies"] = json::parse(SerializeLayup(*f.layup));
    }
    if (f.harness) {
        j["harness"] = json::parse(SerializeHarness(*f.harness));
    }
    if (withGeometry && f.cage) {
        j["cage"] = json::parse(SerializeCage(*f.cage));
    }
    if (f.suppressed) {
        j["suppressed"] = true;
    }
    return j;
}

void ApplyFields(FeatureNode& f, const json& fields, const ICommandSession& session) {
    if (!fields.is_object()) {
        throw ApiError("A feature must be an object with a type");
    }
    if (f.id.empty()) {
        if (!fields.contains("type")) {
            throw ApiError("A feature needs a type, such as Box or ExtrudeSketch");
        }
        f.type = TypeIn(TextIn(fields.at("type"), "type"));
        if (f.type == FeatureType::ImportedBody) {
            throw ApiError("An imported body cannot be added this way");
        }
    }
    // Faces are looked up on their body, so that one comes first.
    if (fields.contains("body")) {
        const auto name = TextIn(fields.at("body"), "body");
        f.targetBodyId = name.empty() ? name : FindBody(name, session);
    } else if (f.id.empty() && (BodyEffectOf(f.type) == BodyEffect::Changes || fields.contains("face"))) {
        const auto bodies = session.ListBodies();
        if (bodies.size() != 1) {
            throw ApiError(bodies.empty() ? "There is no body yet that this could change" : "Say which body to change");
        }
        f.targetBodyId = bodies.front().id;
    }
    if (fields.contains("toolBody")) {
        f.toolBodyId = FindBody(TextIn(fields.at("toolBody"), "toolBody"), session);
    }
    const auto faceOf = [&](const std::string& body, const std::string& name) { return name.empty() ? name : FindFace(body, name, session); };
    for (const auto& [key, value] : fields.items()) {
        if (key == "type" || key == "body" || key == "toolBody" || key == "id" || key == "feature" || key == "suppressed") {
            continue;
        }
        if (key == "name") {
            f.name = TextIn(value, key);
        } else if (key == "text" && (f.type == FeatureType::Finish || f.type == FeatureType::GlueJoint || f.type == FeatureType::Weld)) {
            f.text = TextIn(value, key);
        } else if (key == "face") {
            std::string bodyId = f.targetBodyId;
            if (f.type == FeatureType::LoftSketch) { // The end of a loft is on a body of its own.
                bodyId = fields.contains("toolBodies") && !TextsIn(fields.at("toolBodies"), "toolBodies").empty()
                             ? FindBody(TextsIn(fields.at("toolBodies"), "toolBodies").front(), session)
                         : f.toolBodyIds.empty() ? std::string()
                                                 : f.toolBodyIds.front();
            }
            f.targetFaceId = faceOf(bodyId, TextIn(value, key));
        } else if (key == "faces") {
            f.targetFaceIds.clear();
            const bool connects = f.type == FeatureType::Pipe || f.type == FeatureType::Harness || f.type == FeatureType::ConnectFaces;
            for (const auto& name : TextsIn(value, key)) {
                f.targetFaceIds.push_back(connects ? FindPlace(name, session) : faceOf(f.targetBodyId, name));
            }
        } else if (key == "edges") {
            f.targetEdgeIds = TextsIn(value, key);
        } else if (key == "toolEdges") {
            f.toolEdgeIds = TextsIn(value, key);
        } else if (key == "law" && f.type == FeatureType::SweepSketch) {
            f.law.clear();
            for (const auto& row : value) {
                if (!row.is_array() || row.size() != 3 || !std::all_of(row.begin(), row.end(), [](const auto& n) { return n.is_number(); })) {
                    throw ApiError("Each row of the law must be [part of the length, size, twist in degrees]");
                }
                f.law.push_back({row[0].template get<double>(), row[1].template get<double>(), row[2].template get<double>()});
            }
        } else if (key == "match" && f.type == FeatureType::LoftSketch) {
            f.matchedPlaces.clear();
            for (const auto& row : value) {
                if (!row.is_array() || !std::all_of(row.begin(), row.end(), [](const auto& n) { return n.is_number(); })) {
                    throw ApiError("Each row of match must be a list of numbers, one for each section");
                }
                f.matchedPlaces.push_back(row.template get<std::vector<double>>());
            }
        } else if (key == "moves" && f.type == FeatureType::ControlPoints) {
            f.pointMoves.clear();
            for (const auto& move : value) {
                if (!move.is_array() || move.size() != 5 || !std::all_of(move.begin(), move.end(), [](const auto& n) { return n.is_number(); })) {
                    throw ApiError("Each of the moves must be [row, column, x, y, z]");
                }
                f.pointMoves.push_back({package::WholeNumber(move[0]), package::WholeNumber(move[1]),
                                        {move[2].template get<double>(), move[3].template get<double>(), move[4].template get<double>()}});
            }
        } else if (key == "places" && f.type == FeatureType::MeshEdit) {
            f.places.clear();
            for (const auto& place : value) {
                if (!place.is_array() || place.size() != 3 || !std::all_of(place.begin(), place.end(), [](const auto& n) { return n.is_number(); })) {
                    throw ApiError("Each of the places must be [x, y, z]");
                }
                f.places.push_back({place[0].template get<double>(), place[1].template get<double>(), place[2].template get<double>()});
            }
        } else if (key == "toolFace") {
            f.toolFaceId = faceOf(f.toolBodyId, TextIn(value, key));
        } else if (key == "toolBodies") {
            f.toolBodyIds.clear();
            for (const auto& name : TextsIn(value, key)) {
                f.toolBodyIds.push_back(FindBody(name, session));
            }
        } else if (key == "sketch" || key == "reference") {
            const auto name = TextIn(value, key);
            f.referenceFeatureId = name.empty() ? name : FindFeature(name, session);
        } else if (key == "references") {
            f.referenceFeatureIds.clear();
            for (const auto& name : TextsIn(value, key)) {
                f.referenceFeatureIds.push_back(name.empty() ? name : FindFeature(name, session)); // A side of a bridge may have none
            }
        } else if (key == "operation") {
            const auto index = IndexOf(kOperations, TextIn(value, key));
            if (!index) {
                throw ApiError("operation must be one of these: " + Joined(kOperations));
            }
            f.booleanOp = static_cast<kernel::BooleanOp>(*index);
        } else if (key == "origin") {
            f.origin = VectorIn(value, key);
        } else if (key == "direction") {
            f.direction = VectorIn(value, key);
        } else if (key == "frame") {
            if (!value.is_object() || !value.contains("origin") || !value.contains("normal") || !value.contains("xDirection")) {
                throw ApiError("frame needs origin, normal and xDirection");
            }
            f.plane = {VectorIn(value["origin"], "origin"), VectorIn(value["normal"], "normal"), VectorIn(value["xDirection"], "xDirection")};
        } else if (key == "polygon") {
            if (!value.is_array()) {
                throw ApiError("polygon must be a list of points");
            }
            f.polygon.clear();
            for (const auto& point : value) {
                if (!point.is_array() || point.size() != 2) {
                    throw ApiError("polygon must be a list of points with two numbers each");
                }
                f.polygon.push_back({PlainNumber(point[0], key), PlainNumber(point[1], key)});
            }
        } else if ((key == "shapes" && f.type == FeatureType::Sketch) || (key == "at" && IsKnownParameter(f.type, param::kOffsetU))) {
            continue; // These need the face or the plane, so they come last.
        } else if (key == "geometry" && (f.type == FeatureType::Sketch || f.type == FeatureType::SheetMetalPunch)) {
            auto sketch = ParseSketch(value.dump());
            if (!sketch) {
                throw ApiError(sketch.error);
            }
            f.sketch = std::make_shared<const SketchData>(std::move(sketch.value));
        } else if (key == "space" && f.type == FeatureType::Sketch3D) {
            auto sketch = ParseSpaceSketch(value.dump());
            if (!sketch) {
                throw ApiError(sketch.error);
            }
            f.space = std::make_shared<const SpaceSketch>(std::move(sketch.value));
        } else if (key == "harness" && f.type == FeatureType::Harness) {
            if (value.is_null()) {
                f.harness.reset();
                continue;
            }
            auto plan = ParseHarness(value.dump());
            if (!plan) {
                throw ApiError(plan.error);
            }
            f.harness = std::make_shared<const generators::HarnessPlan>(std::move(plan.value));
        } else if (key == "plies" && f.type == FeatureType::CompositeLayup) {
            auto layup = ParseLayup(value.dump());
            if (!layup) {
                throw ApiError(layup.error);
            }
            f.layup = std::make_shared<const Layup>(std::move(layup.value));
        } else if (key == "cage" && f.type == FeatureType::Freeform) {
            auto cage = ParseCage(value.dump());
            if (!cage) {
                throw ApiError(cage.error);
            }
            f.cage = std::make_shared<const freeform::Cage>(std::move(cage.value));
        } else if (IsKnownParameter(f.type, key)) {
            SetParameterIn(f, key, value, session);
        } else {
            Names known;
            for (const auto name : AllowedParameters(f.type)) {
                known.emplace_back(name);
            }
            throw ApiError(FeatureTypeName(f.type) + " has no field '" + key + "'. Its parameters are: " +
                           (known.empty() ? "none" : Joined(known)));
        }
    }
    if (const auto shapes = fields.find("shapes"); shapes != fields.end()) {
        const auto plane = session.PlaneForSketch(f);
        if (!plane) {
            throw ApiError(plane.error);
        }
        f.sketch = std::make_shared<const SketchData>(DrawShapes(*shapes, plane.value, session));
    }
    if (const auto at = fields.find("at"); at != fields.end()) {
        const auto plane = session.GetFacePlane(f.targetBodyId, f.targetFaceId);
        if (!plane) {
            throw ApiError("'at' needs a flat face");
        }
        const auto place = OnPlane(VectorIn(*at, "at"), plane.value);
        f.parameters[param::kOffsetU] = place.u;
        f.parameters[param::kOffsetV] = place.v;
        f.placedFromArea = false;
        f.formulas.erase(param::kOffsetU);
        f.formulas.erase(param::kOffsetV);
    }
    if (f.type == FeatureType::Sketch && !f.sketch) {
        f.sketch = std::make_shared<const SketchData>();
    }
}

} // namespace spark3d::services::automation
