#include "builtin_tools.hpp"

#include "spark3d/services/automation/model_api.hpp"

#include <algorithm>
#include <cstddef>
#include <utility>

namespace spark3d::services::mcp {

namespace {

json Property(const char* type, const char* description) {
    return {{"type", type}, {"description", description}};
}

json ArrayOf(json items, const char* description) {
    return {{"type", "array"}, {"items", std::move(items)}, {"description", description}};
}

json ObjectSchema(json properties, json required = json::array()) {
    return {
        {"type", "object"},
        {"properties", std::move(properties)},
        {"required", std::move(required)},
    };
}

/// The tools for simulation and series of sizes, which scripts do not have.
std::vector<ToolDefinition> SimulationTools() {
    const json text = {{"type", "string"}};
    const json number = {{"type", "number"}};
    const json body = Property("string", "Body ID from list_bodies (default body_1)");
    const json rule = ObjectSchema(
        {
            {"name", Property("string", "Rule name (default: the target)")},
            {"target", Property("string", "Parameter that the rule sets")},
            {"expression", Property("string", "Formula, for example dx * 0.1")},
        },
        {"target", "expression"});
    json values = ArrayOf(number, "Values to try, in order. At most 200, because Spark Designer waits until all are done");
    values["maxItems"] = 200;
    return {
        {"mesh_assign_boundary", "Assign named CAD faces to a Gmsh 2D Physical Group boundary condition",
         ObjectSchema(
             {
                 {"group_name", Property("string", "Physical group name, for example FIXED")},
                 {"body_id", body},
                 {"face_ids", ArrayOf(text, "Face IDs from list_faces")},
             },
             {"group_name", "face_ids"})},
        {"sim_get_summary", "Read the latest FEA/CFD simulation summary", ObjectSchema(json::object())},
        {"automation_trade_study",
         "Give a parameter of a feature several values in turn, and report the volume, mass and estimated peak von "
         "Mises stress for each. The last value stays",
         ObjectSchema(
             {
                 {"feature_id", Property("string", "Feature to vary")},
                 {"body_id", body},
                 {"param_name", Property("string", "Parameter to vary (default dz)")},
                 {"values", values},
                 {"rules", ArrayOf(rule, "Formulas that set dependent parameters")},
                 {"density_kg_m3", Property("number", "Material density (default 2700)")},
                 {"load_n", Property("number", "Tip load in N (default 1000)")},
             },
             {"feature_id", "values"}),
         true},
    };
}

} // namespace

const std::vector<ToolDefinition>& BuiltInTools() {
    static const std::vector<ToolDefinition> tools = [] {
        std::vector<ToolDefinition> list;
        for (const auto& command : automation::ModelApi::Commands()) {
            list.push_back({command.name, command.description, json::parse(command.schema), command.changes});
        }
        for (auto& tool : SimulationTools()) {
            list.push_back(std::move(tool));
        }
        return list;
    }();
    return tools;
}

std::string CheckAgainstSchema(const json& value, const json& schema, const std::string& where) {
    if (!schema.contains("type")) {
        return {};
    }
    const std::string type = schema.at("type").get<std::string>();
    const bool fits = (type == "string" && value.is_string()) ||
                      (type == "number" && value.is_number()) ||
                      (type == "integer" && value.is_number_integer()) ||
                      (type == "boolean" && value.is_boolean()) ||
                      (type == "array" && value.is_array()) ||
                      (type == "object" && value.is_object());
    if (!fits) {
        return where + " must be " + (type == "array" || type == "object" || type == "integer" ? "an " : "a ") + type;
    }
    if (schema.contains("enum") && std::find(schema["enum"].begin(), schema["enum"].end(), value) == schema["enum"].end()) {
        return where + " must be one of " + Dump(schema["enum"]);
    }
    if (type == "array") {
        if (value.size() < schema.value("minItems", std::size_t{0}) ||
            value.size() > schema.value("maxItems", value.size())) {
            return where + " has the wrong number of items";
        }
        for (std::size_t i = 0; i < value.size(); ++i) {
            const auto error = CheckAgainstSchema(
                value[i], schema.at("items"), where + "[" + std::to_string(i) + "]");
            if (!error.empty()) {
                return error;
            }
        }
    } else if (type == "object") {
        for (const auto& name : schema.value("required", json::array())) {
            if (!value.contains(name.get<std::string>())) {
                return where + "." + name.get<std::string>() + " is required";
            }
        }
        const json properties = schema.value("properties", json::object());
        for (const auto& [name, propertySchema] : properties.items()) {
            if (value.contains(name)) {
                const auto error = CheckAgainstSchema(value[name], propertySchema, where + "." + name);
                if (!error.empty()) {
                    return error;
                }
            }
        }
    }
    return {};
}

} // namespace spark3d::services::mcp
