#include "tool_arguments.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <string>
#include <utility>

namespace spark3d::services::mcp {

namespace {

using json = nlohmann::json;

bool Contains(const json& list, const json& value) {
    return std::find(list.begin(), list.end(), value) != list.end();
}

bool HoldsNothing(const json& value, const json& schema) {
    if (value.is_null()) {
        return true;
    }
    const bool isEmpty = (value.is_string() && value.get_ref<const std::string&>().empty()) || ((value.is_array() || value.is_object()) && value.empty());
    if (!isEmpty || !schema.contains("type")) {
        return false;
    }
    // An empty text or list can be meant where one fits.
    return schema["type"] != value.type_name() || (schema.contains("enum") && !Contains(schema["enum"], value));
}

} // namespace

json WithoutEmptyOptions(json arguments, const json& schema) {
    if (arguments.is_array() && schema.contains("items")) {
        for (auto& item : arguments) {
            item = WithoutEmptyOptions(std::move(item), schema["items"]);
        }
    }
    if (!arguments.is_object() || !schema.contains("properties")) {
        return arguments;
    }
    const json required = schema.value("required", json::array());
    for (const auto& [name, property] : schema["properties"].items()) {
        const auto given = arguments.find(name);
        if (given == arguments.end()) {
            continue;
        }
        if (!Contains(required, name) && HoldsNothing(*given, property)) {
            arguments.erase(given);
        } else {
            *given = WithoutEmptyOptions(std::move(*given), property);
        }
    }
    return arguments;
}

} // namespace spark3d::services::mcp
