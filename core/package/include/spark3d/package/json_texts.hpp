#pragma once

#include "spark3d/package/package.hpp"

#include <map>
#include <string>

// Settings and records are texts for SPARK3D, and many of them are JSON. In a file, such a text stands as the JSON that it
// is, so that other programs can read it without unpacking a text first. Older files have the texts.
namespace spark3d::package {

/// The text that a value in a file stands for
template <class Json>
[[nodiscard]] std::string TextFrom(const Json& value) {
    return value.is_string() ? value.template get<std::string>() : value.dump();
}

/// A list or an object when the text is one and comes back from it letter by letter, otherwise the text itself
template <class Json>
[[nodiscard]] Json ValueFor(const std::string& text) {
    if ((text.starts_with('{') || text.starts_with('[')) && !IsTooDeep(text)) {
        Json value = Json::parse(text, nullptr, false);
        if (!value.is_discarded() && value.dump(-1, ' ', false, Json::error_handler_t::replace) == text) {
            return value;
        }
    }
    return Json(text);
}

template <class Json>
[[nodiscard]] std::map<std::string, std::string> TextsFrom(const Json& object) {
    std::map<std::string, std::string> out;
    for (const auto& [name, value] : object.template get_ref<const typename Json::object_t&>()) {
        out.emplace(name, TextFrom(value));
    }
    return out;
}

template <class Json>
[[nodiscard]] Json ValuesFor(const std::map<std::string, std::string>& texts) {
    Json out = Json::object();
    for (const auto& [name, text] : texts) {
        out[name] = ValueFor<Json>(text);
    }
    return out;
}

} // namespace spark3d::package
