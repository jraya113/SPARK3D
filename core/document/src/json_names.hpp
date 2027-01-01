#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <nlohmann/json.hpp>

#include <cmath>
#include <stdexcept>
#include <string>

namespace spark3d::document {

template <typename Enum>
struct NamedValue {
    Enum value;
    const char* name;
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

inline double Finite(double value) {
    if (!std::isfinite(value)) {
        throw std::runtime_error("the document has a value that is not a number");
    }
    return value;
}

inline nlohmann::json ToJson(const kernel::Vec3& v) {
    return nlohmann::json::array({Finite(v.x), Finite(v.y), Finite(v.z)});
}

inline kernel::Vec3 Vec3From(const nlohmann::json& j) {
    return {j.at(0).get<double>(), j.at(1).get<double>(), j.at(2).get<double>()};
}

} // namespace spark3d::document
