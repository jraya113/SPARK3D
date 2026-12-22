#pragma once

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::rocketry {

/// One element of an OpenRocket design, such as a body tube or the length of one.
struct OpenRocketNode {
    std::string name;
    std::string text; ///< Without the spaces around it.
    std::map<std::string, std::string, std::less<>> attributes;
    std::vector<OpenRocketNode> children;

    [[nodiscard]] const OpenRocketNode* Child(std::string_view childName) const;
    /// The text of a child, or nothing.
    [[nodiscard]] std::string Text(std::string_view childName) const;
    /// The number that a child holds. "auto 0.0125" gives 0.0125, and "auto" alone gives nothing.
    [[nodiscard]] std::optional<double> Number(std::string_view childName) const;
    [[nodiscard]] double Number(std::string_view childName, double fallback) const;
    [[nodiscard]] std::string Attribute(std::string_view key) const;
    [[nodiscard]] double AttributeNumber(std::string_view key, double fallback) const;
};

struct OpenRocketFile {
    OpenRocketNode root;
    std::string error; ///< In plain words. Empty when the file could be read.
};

/// Reads the bytes of an OpenRocket design (`.ork`), packed as a zip or gzip file or not at all.
[[nodiscard]] OpenRocketFile ReadOpenRocketFile(std::string_view bytes);

} // namespace spark3d::rocketry
