#pragma once

// How the items of a drawing are written into its file. What cannot be read throws an exception, which `Parse` turns
// into a message.

#include "spark3d/drawing/drawing.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <string>
#include <vector>

namespace spark3d::drawing::detail {

using nlohmann::json;

/// A value and its name in saved files. Add new names, but never change or reuse an existing one.
template <typename Enum>
struct NamedValue {
    Enum value;
    const char* name;
};

template <typename Table, typename Enum>
[[nodiscard]] const char* NameOf(const Table& table, Enum value) {
    return std::find_if(table.begin(), table.end(), [&](const auto& entry) { return entry.value == value; })->name;
}

template <typename Table>
[[nodiscard]] auto ValueOf(const Table& table, const json& j) {
    const auto name = j.get<std::string>();
    const auto it = std::find_if(table.begin(), table.end(), [&](const auto& entry) { return name == entry.name; });
    if (it == table.end()) {
        throw std::runtime_error("unknown name " + name);
    }
    return it->value;
}

[[nodiscard]] inline json ToJson(const Vec2& p) { return json::array({p.u, p.v}); }

[[nodiscard]] inline json ToJson(const Vec3& p) { return json::array({p.x, p.y, p.z}); }

/// JSON has no infinity, but 1e999 reads as one.
[[nodiscard]] inline double Number(const json& j) {
    const double value = j.get<double>();
    if (!std::isfinite(value)) {
        throw std::runtime_error("a number is out of range");
    }
    return value;
}

[[nodiscard]] inline double Positive(const json& j) {
    const double value = Number(j);
    if (!(value > 0.0)) {
        throw std::runtime_error("a size is not positive");
    }
    return value;
}

[[nodiscard]] inline double NotNegative(const json& j) {
    const double value = Number(j);
    if (value < 0.0) {
        throw std::runtime_error("a size is negative");
    }
    return value;
}

[[nodiscard]] inline Vec2 Vec2From(const json& j) { return {Number(j.at(0)), Number(j.at(1))}; }

/// A switch that older files do not have.
[[nodiscard]] inline bool Switch(const json& j, const char* name) {
    const auto it = j.find(name);
    return it != j.end() && it->get<bool>();
}

/// A list that files of version 1 do not have.
[[nodiscard]] inline json ListIn(const json& j, const char* name) {
    const auto it = j.find(name);
    return it == j.end() ? json::array() : *it;
}

// In view_json.cpp
[[nodiscard]] json ToJson(const OwnTitleBlock& block);
[[nodiscard]] OwnTitleBlock BlockFrom(const json& j);
[[nodiscard]] json ToJson(const View& v);
[[nodiscard]] View ViewFrom(const json& j);

// In item_json.cpp
[[nodiscard]] json ToJson(const std::vector<Anchor>& all);
[[nodiscard]] std::vector<Anchor> AnchorsFrom(const json& j);
[[nodiscard]] json ToJson(const Dimension& d);
[[nodiscard]] Dimension DimensionFrom(const json& j);
[[nodiscard]] json ToJson(const Note& n);
[[nodiscard]] Note NoteFrom(const json& j);
[[nodiscard]] json ToJson(const Symbol& s);
[[nodiscard]] Symbol SymbolFrom(const json& j);
[[nodiscard]] json ToJson(const Table& t);
[[nodiscard]] Table TableFrom(const json& j);
[[nodiscard]] json ToJson(const CenterItem& c);
[[nodiscard]] CenterItem CenterFrom(const json& j);
[[nodiscard]] json ToJson(const SheetSketch& s);
[[nodiscard]] SheetSketch SketchFrom(const json& j);
[[nodiscard]] json ToJson(const SheetPicture& p);
[[nodiscard]] SheetPicture PictureFrom(const json& j);

// In sign_json.cpp
[[nodiscard]] json ToJson(const Sign& s);
[[nodiscard]] Sign SignFrom(const json& sign);

// In style_json.cpp
[[nodiscard]] json ToJson(const Styles& styles);
[[nodiscard]] Styles StylesFrom(const json& j);

} // namespace spark3d::drawing::detail
