#pragma once

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::bim_engines {

/// An element of an XML text with all that is in it. Names are without what is in front of a colon.
struct XmlElement {
    std::string name;
    std::map<std::string, std::string, std::less<>> attributes;
    std::string text; // Without spaces around it
    std::vector<XmlElement> children;

    /// The first one with this name, or null
    [[nodiscard]] const XmlElement* Child(std::string_view wanted) const;
    /// The text of the child with this name, or an empty one
    [[nodiscard]] std::string TextOf(std::string_view wanted) const;
    [[nodiscard]] std::string Attribute(std::string_view wanted) const;
    /// Every element with this name at any depth, not looking into those that are found
    [[nodiscard]] std::vector<const XmlElement*> Every(std::string_view wanted) const;
};

/// The outermost element. Nothing when the text has none, or when elements are not closed in order.
[[nodiscard]] std::optional<XmlElement> ParseXml(std::string_view text);

/// The text for between two tags or for an attribute
[[nodiscard]] std::string XmlText(std::string_view text);

} // namespace spark3d::bim_engines
