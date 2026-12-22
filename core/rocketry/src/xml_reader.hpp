#pragma once

#include <map>
#include <optional>
#include <string>
#include <string_view>

namespace spark3d::rocketry {

struct Tag {
    std::string name;
    std::map<std::string, std::string, std::less<>> attributes;
    bool closing = false;
};

/// Reads a whole number or decimal with a point, whatever the language of the computer.
[[nodiscard]] std::optional<double> ToNumber(std::string_view text);

/// Text of an XML file with its entities, such as `&amp;`, replaced.
[[nodiscard]] std::string Unescape(std::string_view text);

/// The next element of an XML text, or nothing at the end. Skips comments and the header.
[[nodiscard]] std::optional<Tag> NextTag(std::string_view text, std::size_t& at);

} // namespace spark3d::rocketry
