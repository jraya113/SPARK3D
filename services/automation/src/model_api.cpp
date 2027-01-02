#include "spark3d/services/automation/model_api.hpp"

#include "check_collisions.hpp"
#include "feature_schema.hpp"
#include "list_geometry.hpp"
#include "request_checks.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/kernel/compare.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/measure.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <algorithm>
#include <array>
#include <functional>
#include <map>

namespace spark3d::services::automation {

using namespace document;

namespace {

json Done(const CommandResult& result) {
    if (!result.ok) {
        throw ApiError(result.error);
    }
    json j = json::object();
    if (!result.affectedFeatureIds.empty()) {
        j["feature"] = result.affectedFeatureIds.front();
    }
    auto bodies = result.affectedBodyIds;
    std::sort(bodies.begin(), bodies.end());
    bodies.erase(std::unique(bodies.begin(), bodies.end()), bodies.end());
    j["bodies"] = bodies;
    if (!result.notes.empty()) {
        j["notes"] = result.notes;
    }
    if (!result.failedFeatureIds.empty()) {
        j["failedFeatures"] = result.failedFeatureIds;
    }
    return j;
}

json ListBodies(ICommandSession& session, const json&) {
    json list = json::array();
    for (const auto& b : session.ListBodies()) {
        list.push_back({{"id", b.id}, {"name", b.name}, {"faces", b.faceCount}, {"edges", b.edgeCount}, {"volume", Tidy(b.volume)}, {"box", BoxToJson(b.bounds)}});
    }
    return list;
}

json ListFeatures(ICommandSession& session, const json&) {
    json list = json::array();
    for (const auto& f : session.ListFeatures()) {
        json j = FeatureToJson(f, false);
        if (!f.outputBodyId.empty()) {
            j["makes"] = f.outputBodyId;
        }
        if (f.type == FeatureType::Sketch) {
            j["frame"] = FrameToJson(f.plane);
        }
        if (!f.error.empty()) {
            j["error"] = f.error;
        }
        if (f.rolledBack) {
            j["afterEndOfPart"] = true;
        }
        list.push_back(std::move(j));
    }
    return list;
}

json ListParameters(ICommandSession& session, const json&) {
    json list = json::array();
    for (const auto& p : session.ListGlobalParameters()) {
        list.push_back({{"name", p.name}, {"formula", p.expression}, {"value", Tidy(p.value)}});
    }
    return list;
}

kernel::Shape ShapeOf(const std::string& body, const ICommandSession& session) {
    const auto shape = session.GetBodyShape(body);
    if (!shape) {
        throw ApiError(shape.error);
    }
    return shape.value;
}

json Compare(ICommandSession& session, const json& arguments) {
    const auto original = FindBody(TextOf(arguments, "original"), session);
    const auto rebuilt = FindBody(TextOf(arguments, "rebuilt"), session);
    if (original == rebuilt) {
        throw ApiError("Both names mean the same body");
    }
    const auto result = kernel::CompareShapes(ShapeOf(original, session), ShapeOf(rebuilt, session));
    if (!result) {
        throw ApiError(result.error);
    }
    const auto& difference = result.value;
    const auto regions = [](const std::vector<kernel::DifferentRegion>& all) {
        constexpr std::size_t kMost = 20; // The largest ones are enough to see what to change next.
        json list = json::array();
        for (std::size_t i = 0; i < std::min(all.size(), kMost); ++i) {
            list.push_back({{"volume", Tidy(all[i].volume)}, {"box", BoxToJson(all[i].bounds)}});
        }
        return json{{"regions", all.size()}, {"largest", list}};
    };
    return {{"match", Tidy(difference.Match())}, {"originalVolume", Tidy(difference.originalVolume)}, {"rebuiltVolume", Tidy(difference.rebuiltVolume)}, {"missing", regions(difference.missing)}, {"extra", regions(difference.extra)}};
}

json CrossSection(ICommandSession& session, const json& arguments) {
    const auto body = BodyOf(arguments, session);
    const auto cut = kernel::CrossSection(ShapeOf(body, session), PlaneFrom(arguments));
    if (!cut) {
        throw ApiError(cut.error);
    }
    double area = 0.0;
    for (const auto& face : kernel::KernelAdapter::EnumerateFaces(cut.value)) {
        area += face.area;
    }
    json edges = json::array();
    for (const auto& edge : kernel::KernelAdapter::EnumerateEdges(cut.value)) {
        edges.push_back(EdgeToJson(edge, cut.value));
    }
    return {{"area", Tidy(area)}, {"edges", edges}};
}

/// "body_1", "body_1/face/0" or "body_1/edge/0".
kernel::MeasuredItem ItemOf(const ICommandSession& session, const std::string& name) {
    kernel::MeasuredItem item;
    const auto slash = name.find('/');
    const auto body = slash == std::string::npos ? FindBody(name, session) : name.substr(0, slash);
    const auto shape = session.GetBodyShape(body);
    if (!shape) {
        throw ApiError(shape.error);
    }
    item.body = shape.value;
    if (slash == std::string::npos) {
        return item;
    }
    const bool isFace = name.compare(slash, 6, "/face/") == 0;
    const auto index = isFace ? session.ResolveFaceIndex(body, name) : session.ResolveEdgeIndex(body, name);
    if (!index) {
        throw ApiError("There is no face or edge '" + name + "'");
    }
    item.kind = isFace ? kernel::MeasuredItem::Kind::Face : kernel::MeasuredItem::Kind::Edge;
    item.index = *index;
    return item;
}

json Measure(ICommandSession& session, const json& arguments) {
    const auto first = ItemOf(session, TextOf(arguments, "item"));
    const auto put = [](json& to, const char* name, const std::optional<double>& value) {
        if (value) {
            to[name] = Tidy(*value);
        }
    };
    json j = json::object();
    if (arguments.contains("to")) {
        const auto result = kernel::MeasureSeparation(first, ItemOf(session, TextOf(arguments, "to")));
        if (!result) {
            throw ApiError(result.error);
        }
        j = {{"distance", Tidy(result.value.distance)}, {"from", ToJson(result.value.from)}, {"to", ToJson(result.value.to)}};
        put(j, "angle", result.value.angleDegrees);
        put(j, "centerDistance", result.value.centerDistance);
        return j;
    }
    const auto result = kernel::MeasureSize(first);
    if (!result) {
        throw ApiError(result.error);
    }
    put(j, "volume", result.value.volume);
    put(j, "area", result.value.area);
    put(j, "length", result.value.length);
    put(j, "perimeter", result.value.perimeter);
    put(j, "radius", result.value.radius);
    put(j, "arc", result.value.arcDegrees);
    if (result.value.box) {
        j["box"] = BoxToJson(*result.value.box);
    }
    return j;
}

/// "Hole2" for the second hole. The kinds that start from a sketch leave that word out.
std::string NewName(FeatureType type, const ICommandSession& session) {
    std::string base = FeatureTypeName(type);
    if (constexpr std::string_view kEnd = "Sketch"; base.size() > kEnd.size() && base.ends_with(kEnd)) {
        base.resize(base.size() - kEnd.size());
    }
    const auto features = session.ListFeatures();
    for (int number = 1;; ++number) {
        const std::string name = base + std::to_string(number);
        if (std::none_of(features.begin(), features.end(), [&](const auto& f) { return f.name == name; })) {
            return name;
        }
    }
}

json AddFeature(ICommandSession& session, const json& arguments) {
    FeatureNode f;
    ApplyFields(f, arguments, session);
    CheckSizes(f);
    const std::string asked = f.name;
    f.name = asked.empty() ? NewName(f.type, session) : FreeName(asked, session);
    const auto held = HoldWhereAsked(f, arguments, true);
    auto result = session.AddFeature(f);
    result.error = WithRemedy(result.error, f);
    result.notes.insert(result.notes.end(), held.begin(), held.end());
    if (!asked.empty() && f.name != asked) {
        result.notes.push_back("Another feature is called '" + asked + "', so this one is '" + f.name + "'");
    }
    if (f.type == FeatureType::Hole && f.referenceFeatureId.empty() && f.targetEdgeIds.empty() && !arguments.contains("at") &&
        !f.parameters.contains(param::kOffsetU) && !f.parameters.contains(param::kOffsetV)) {
        result.notes.emplace_back("The hole is at the center of the face, because the request names no place");
    }
    json j = Done(result);
    const auto added = session.GetFeature(result.affectedFeatureIds.at(0));
    j["name"] = added->name;
    if (!added->outputBodyId.empty()) {
        j["body"] = added->outputBodyId;
    } else if (BodyEffectOf(added->type) != BodyEffect::None) {
        j["body"] = added->targetBodyId;
    }
    if (added->type == FeatureType::Sketch) {
        j["frame"] = FrameToJson(added->plane);
    }
    if (arguments.value("suppressed", json(false)) == json(true)) {
        Done(session.SetSuppressed(added->id, true));
    }
    return j;
}

json ChangeFeature(ICommandSession& session, const json& arguments) {
    const auto id = FindFeature(TextOf(arguments, "feature"), session);
    auto f = *session.GetFeature(id);
    const std::string before = f.name;
    ApplyFields(f, arguments, session);
    f.name = f.name == before ? before : FreeName(f.name, session);
    const auto held = HoldWhereAsked(f, arguments, false);
    auto result = session.UpdateFeature(f);
    result.error = WithRemedy(result.error, f);
    result.notes.insert(result.notes.end(), held.begin(), held.end());
    json j = Done(result);
    j["feature"] = id; // In an assembly the first part is rebuilt too, and comes first.
    return j;
}

json RemoveFeature(ICommandSession& session, const json& arguments) {
    const bool all = arguments.value("withDependents", json(false)) == json(true);
    return Done(session.RemoveFeature(FindFeature(TextOf(arguments, "feature"), session), all));
}

json Suppress(ICommandSession& session, const json& arguments) {
    const bool suppressed = arguments.value("suppressed", json(true)) == json(true);
    return Done(session.SetSuppressed(FindFeature(TextOf(arguments, "feature"), session), suppressed));
}

json SetParameters(ICommandSession& session, const json& arguments) {
    std::vector<ParameterInput> inputs;
    const auto values = arguments.find("values");
    if (values == arguments.end() || !values->is_object()) {
        throw ApiError("'values' must hold the parameters, such as {\"width\": \"40\"}");
    }
    for (const auto& [name, value] : values->items()) {
        if (!value.is_string() && !value.is_number()) {
            throw ApiError("The parameter " + name + " needs a number or a formula");
        }
        inputs.push_back({name, value.is_string() ? value.get<std::string>() : value.dump()});
    }
    return Done(session.SetGlobalParameters(inputs));
}

json RemoveParameter(ICommandSession& session, const json& arguments) {
    return Done(session.RemoveGlobalParameter(TextOf(arguments, "name")));
}

json Evaluate(ICommandSession& session, const json& arguments) {
    const auto result = session.EvaluateFormula(TextOf(arguments, "formula"));
    if (!result) {
        throw ApiError(result.error);
    }
    return result.value;
}

json ListConfigurations(ICommandSession& session, const json&) {
    const auto table = session.Configurations();
    json rows = json::array();
    for (const auto& row : table.rows) {
        rows.push_back({{"name", row.name}, {"parameters", row.parameters}});
    }
    return {{"active", table.active}, {"rows", rows}};
}

json ActivateConfiguration(ICommandSession& session, const json& arguments) {
    return Done(session.ActivateConfiguration(TextOf(arguments, "name")));
}

/// What the part consists of after a step back or forward, because the step itself names nothing.
json WhatIsThere(const CommandResult& result, const ICommandSession& session) {
    json j = Done(result);
    j["bodies"] = json::array();
    for (const auto& body : session.ListBodies()) {
        j["bodies"].push_back(body.id);
    }
    const auto features = session.ListFeatures();
    j["features"] = features.size();
    if (!features.empty()) {
        j["lastFeature"] = features.back().name;
    }
    return j;
}

json Undo(ICommandSession& session, const json&) {
    return WhatIsThere(session.Undo(), session);
}

json Redo(ICommandSession& session, const json&) {
    return WhatIsThere(session.Redo(), session);
}

struct Entry {
    ModelCommand command;
    std::function<json(ICommandSession&, const json&)> run;
};

json Text(const char* description) {
    return {{"type", "string"}, {"description", description}};
}

std::string Schema(json properties, const std::vector<std::string>& required = {}) {
    return json{{"type", "object"}, {"properties", std::move(properties)}, {"required", required}}.dump();
}

std::vector<Entry> MakeEntries() {
    const json body = Text("Body ID, or the name of the feature that made it. Not needed when there is only one body");
    const json feature = Text("Feature ID or name");
    const json text = {{"type", "string"}};
    const json texts = {{"type", "array"}, {"items", text}};
    const json point = {{"type", "array"}, {"items", {{"type", "number"}}}, {"minItems", 3}, {"maxItems", 3}};
    const json shapes = {
        {"type", "array"},
        {"items", {{"type", "object"}, {"properties", json::object()}, {"required", {"kind"}}}},
        {"description",
         "What a Sketch holds, in the coordinates of its plane in mm. Each shape has a kind: "
         "rectangle {corner or center, width, height}, circle {center, diameter or radius}, line {from, to}, "
         "polyline {points, closed}, arc {center, from, to}, which always runs counterclockwise around the normal of the plane, or the other way with clockwise: true, slot {from, to, width}, "
         "polygon {center, corner, sides}, ellipse {center, to, other}, spline {points}, point {at}. "
         "Points are [x, y] on the plane, or [x, y, z] in the space of the part. The first axis of a sketch on XY points to X, on YZ to Y, "
         "and on XZ to -X, so there it is safer to give all three. Sizes and points may be formulas, and then follow their parameters. construction: true keeps a shape out of the profile"}};
    const json fields = {
        {"type", Text("Kind of feature, from list_feature_types")},
        {"name", Text("Name in the model browser")},
        {"body", Text("Body to change, by ID or by the name of its feature")},
        {"face", Text("Face ID, or top, bottom, front, back, left or right for an outer flat face")},
        {"at", {{"type", "array"}, {"items", {{"type", "number"}}}, {"description", "For a Hole or Fastener: the point [x, y, z] on the face"}}},
        {"faces", texts},
        {"edges", texts},
        {"sketch", Text("Sketch to use, by ID or name")},
        {"reference", Text("Work plane or work axis to use, by ID or name")},
        {"references", texts},
        {"toolBody", Text("Second body")},
        {"toolBodies", texts},
        {"toolFace", Text("Face on the second body")},
        {"toolEdges", texts},
        {"law", {{"type", "array"}, {"items", {{"type", "array"}, {"items", {{"type", "number"}}}}}, {"description", "For SweepSketch: rows of [part of the length from 0 to 1, size, twist in degrees]"}}},
        {"match", {{"type", "array"}, {"items", {{"type", "array"}, {"items", {{"type", "number"}}}}}, {"description", "For LoftSketch: rows with one place for each section that belong together"}}},
        {"moves", {{"type", "array"}, {"items", {{"type", "array"}, {"items", {{"type", "number"}}}}}, {"description", "For ControlPoints: [row, column, x, y, z] for each point that moves"}}},
        {"places", {{"type", "array"}, {"items", {{"type", "array"}, {"items", {{"type", "number"}}}}}, {"description", "For MeshEdit: points [x, y, z] on the mesh"}}},
        {"operation", Text("Fuse, Cut or Common with the body")},
        {"shapes", shapes},
        {"harness",
         {{"type", "object"},
          {"properties", json::object()},
          {"required", {"connectors", "wires"}},
          {"description",
           "For a Harness: connectors as {name, end, kind, pins, part}, where end counts the ends of the route from 0, kind is none, oneRow, "
           "twoRows or round, and pins is a list of names or a text such as 1-6; and wires as {name, from, fromPin, to, toPin, area, color, "
           "signal}, where from and to are names of connectors and area is the copper in mm2"}}},
        {"plies",
         {{"type", "array"},
          {"items", {{"type", "object"}}},
          {"description",
           "For a CompositeLayup: the layers from the mold outwards, as {material, thickness, angle, boundary}. angle is that of the fibers, and "
           "boundary counts the sketches in references from 0. Without it, the layer covers all of the faces"}}},
        {"cage",
         {{"type", "object"},
          {"properties", json::object()},
          {"required", {"points", "faces"}},
          {"description",
           "For a Freeform: points [x, y, z] around the body, faces as lists of point indices, counterclockwise from outside, best with four "
           "each, and creases as pairs of point indices where the surface stays sharp. The body is the smooth surface of Catmull and Clark, so "
           "it lies a little inside the points"}}},
    };
    const char* const kMore =
        ". The parameters of the kind go beside the other fields, for example {type: Hole, face: top, diameter: 6, "
        "throughAll: true}. Numbers may be formulas such as \"width / 2\". Lengths are in mm, angles in degrees. "
        "But sin, cos and tan in a formula take radians: write sin(deg2rad(30))";
    json changed = fields;
    changed.erase("type");
    changed["feature"] = feature;

    return {
        {{"list_bodies", "Every body with its size and volume", Schema(json::object())}, ListBodies},
        {{"list_features", "The feature tree: every feature with its parameters, in order", Schema(json::object())}, ListFeatures},
        {{"list_feature_types", "The kinds of features that can be added, in a few words. With types, the fields and parameters that these kinds take, and what happens when one is left out. Ask for the kinds you need before you add them",
          Schema({{"types", {{"type", "array"}, {"items", text}, {"description", "Such as [\"Hole\", \"Fillet\"]"}}}})},
         [](ICommandSession&, const json& arguments) { return DescribeFeatureTypes(arguments); }},
        {{"list_faces", "The faces of a body with their IDs, kind, position, normal and radius", Schema({{"body", body}, {"edge", Text("Edge ID, for only the faces that meet there")}})}, ListFaces},
        {{"list_edges", "The edges of a body with their IDs, kind, position and radius. middle is the point halfway along the edge", Schema({{"body", body}, {"face", Text("Face ID, or a side such as top, for only the edges around it")}})}, ListEdges},
        {{"list_parameters", "The parameters of the part with their formulas and values", Schema(json::object())}, ListParameters},
        {{"measure", "The size of a body, face or edge, or with 'to' the distance and angle between two of them",
          Schema({{"item", Text("Body, face or edge ID")}, {"to", Text("Second body, face or edge ID")}}, {"item"})},
         Measure},
        {{"cross_section", "Cuts through a body with a plane, and gives the area and the outlines of the cut. It shows walls, hollows and depths",
          Schema({{"body", body}, {"plane", {{"type", "string"}, {"enum", {"XY", "XZ", "YZ"}}, {"description", "Plane to cut along. Leave it out when you give a normal"}}}, {"offset", {{"type", "number"}, {"description", "Distance of the cut from the origin, along Z, Y or X"}}}, {"origin", point}, {"normal", point}})},
         CrossSection},
        {{"check_collisions",
          "Finds bodies that take the same room, and by how much. With joint, it turns or slides that joint or constraint from one value to another "
          "and checks every step, while the document stays as it is. Overlaps that are shorter than a step can be missed. Without bodies, it checks all of them",
          Schema({{"bodies", texts},
                  {"gap", {{"type", "number"}, {"description", "Without joint: also lists bodies that are closer than this, in mm"}}},
                  {"touching", {{"type", "boolean"}, {"description", "Without joint: also lists bodies that only touch"}}},
                  {"joint", Text("Joint or constraint that moves the parts, by ID or name")},
                  {"value", {{"type", "string"}, {"enum", {"angleDeg", "offset"}}, {"description", "What moves, for a joint that can turn and slide"}}},
                  {"from", {{"type", "number"}, {"description", "Degrees or mm. Left out, the limit of the joint, or 0 degrees"}}},
                  {"to", {{"type", "number"}, {"description", "Degrees or mm. Left out, the limit of the joint, or 360 degrees"}}},
                  {"steps", {{"type", "integer"}, {"description", "24 when left out, and 360 at most"}}}})},
         CheckCollisions},
        {{"compare", "Compares a rebuilt body with the original, where they are. Gives the match from 0 to 1, and where material is missing or too much",
          Schema({{"original", Text("Body ID or name")}, {"rebuilt", Text("Body ID or name")}}, {"original", "rebuilt"})},
         Compare},
        {{"evaluate", "The value of a formula, which can use the parameters of the part. sin, cos and tan take radians, as in sin(deg2rad(30))", Schema({{"formula", text}}, {"formula"})}, Evaluate},
        {{"add_feature", std::string("Adds a feature to the part") + kMore, Schema(fields, {"type"}), true}, AddFeature},
        {{"change_feature", std::string("Changes some fields of a feature and rebuilds the part") + kMore, Schema(changed, {"feature"}), true}, ChangeFeature},
        {{"remove_feature", "Deletes a feature. withDependents also deletes those that need it",
          Schema({{"feature", feature}, {"withDependents", {{"type", "boolean"}}}}, {"feature"}), true},
         RemoveFeature},
        {{"suppress_feature", "Leaves a feature out of the part, or brings it back with suppressed: false",
          Schema({{"feature", feature}, {"suppressed", {{"type", "boolean"}}}}, {"feature"}), true},
         Suppress},
        {{"set_parameters", "Adds or changes parameters of the part, by name. A value is a number or a formula. Answers with the bodies that were built again, which are none when nothing uses the parameters",
          Schema({{"values", {{"type", "object"}, {"properties", json::object()}, {"required", json::array()}}}}, {"values"}), true},
         SetParameters},
        {{"remove_parameter", "Deletes a parameter that no formula uses", Schema({{"name", text}}, {"name"}), true}, RemoveParameter},
        {{"list_configurations", "The versions of the part in its table of sizes", Schema(json::object())}, ListConfigurations},
        {{"activate_configuration", "Changes the part to another version from its table of sizes", Schema({{"name", text}}, {"name"}), true}, ActivateConfiguration},
        {{"undo", "Takes back the last change. Answers with the bodies and the last feature that are there now", Schema(json::object()), true}, Undo},
        {{"redo", "Repeats the change that was taken back", Schema(json::object()), true}, Redo},
    };
}

const std::vector<Entry>& Entries() {
    static const std::vector<Entry> kEntries = MakeEntries();
    return kEntries;
}

/// Text as a JavaScript literal, with short objects on one line.
std::string Script(const json& value) {
    return value.dump(-1, ' ', false, json::error_handler_t::replace);
}

/// An ID such as "body_1/face/feature_2/0", or a list of them, with its parts replaced by variables.
std::string WithVariables(const json& value, const std::map<std::string, std::string>& variables) {
    if (value.is_array()) {
        std::string list;
        for (const auto& item : value) {
            list += (list.empty() ? "" : ", ") + WithVariables(item, variables);
        }
        return "[" + list + "]";
    }
    const auto id = value.get<std::string>();
    if (const auto whole = variables.find(id); whole != variables.end()) {
        return whole->second;
    }
    std::string text;
    for (std::size_t start = 0; start <= id.size();) {
        const auto end = std::min(id.find('/', start), id.size());
        const auto part = variables.find(id.substr(start, end - start));
        text += (start > 0 ? "/" : "") + (part == variables.end() ? id.substr(start, end - start) : "${" + part->second + "}");
        start = end + 1;
    }
    return "`" + text + "`";
}

} // namespace

const std::vector<ModelCommand>& ModelApi::Commands() {
    static const std::vector<ModelCommand> kCommands = [] {
        std::vector<ModelCommand> list;
        for (const auto& entry : Entries()) {
            list.push_back(entry.command);
        }
        return list;
    }();
    return kCommands;
}

kernel::Result<std::string> ModelApi::Call(const std::string& name, const std::string& arguments) {
    using Out = kernel::Result<std::string>;
    const auto& entries = Entries();
    const auto entry = std::find_if(entries.begin(), entries.end(), [&](const auto& e) { return e.command.name == name; });
    if (entry == entries.end()) {
        return Out::Failure("There is no command called '" + name + "'");
    }
    try {
        const json input = arguments.empty() ? json::object() : json::parse(arguments);
        if (!input.is_object()) {
            return Out::Failure("The arguments must be an object");
        }
        return Out::Success(entry->run(session_, input).dump(-1, ' ', false, json::error_handler_t::replace));
    } catch (const std::exception& ex) {
        return Out::Failure(ex.what());
    }
}

kernel::Result<std::string> ModelApi::WriteScript() const {
    using Out = kernel::Result<std::string>;
    std::string text = "// Builds the part again. Run it in an empty document.\n";
    if (const auto parameters = session_.ListGlobalParameters(); !parameters.empty()) {
        text += "model.setParameters({\n";
        for (const auto& p : parameters) {
            text += "    " + p.name + ": " + Script(p.expression) + ",\n";
        }
        text += "});\n";
    }
    // The new part can have other IDs, so everything that a feature refers to is written as a variable.
    constexpr std::string_view kReferences = " body face faces edges sketch reference references toolBody toolBodies toolFace toolEdges ";
    std::map<std::string, std::string> variables;
    const auto features = session_.ListFeatures();
    int number = 0;
    for (auto f : features) {
        FillSizes(f);
        if (f.type == FeatureType::ImportedBody) {
            return Out::Failure("A script cannot make the imported body \"" + f.name + "\"");
        }
        if (f.rolledBack || !f.error.empty()) {
            return Out::Failure("\"" + f.name + "\" is not part of the model as it is now. Move End of Part to the end and repair or delete failed features first");
        }
        const std::string variable = "f" + std::to_string(++number);
        json j = FeatureToJson(f, true);
        j.erase("id");
        text += "const " + variable + " = model.add({\n";
        for (const auto& [key, value] : j.items()) {
            const bool isReference = kReferences.find(" " + key + " ") != std::string_view::npos;
            text += "    " + key + ": " + (isReference ? WithVariables(value, variables) : Script(value)) + ",\n";
        }
        text += "});\n";
        variables[f.id] = variable;
        if (!f.outputBodyId.empty() && f.outputBodyId != f.targetBodyId) {
            variables.emplace(f.outputBodyId, variable + ".body");
        }
    }
    return Out::Success(std::move(text));
}

} // namespace spark3d::services::automation
