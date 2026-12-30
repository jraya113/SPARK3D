#pragma once

#include "xml_tree.hpp"

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace spark3d::bim_engines {

/// What an IDS file allows for a name or a value: one text, a list, a pattern or a range
class IdsValue {
public:
    /// `holder` is the element with the simpleValue or the restriction, such as <value>.
    explicit IdsValue(const XmlElement& holder);

    [[nodiscard]] bool Allows(const std::string& value) const;
    /// For messages, such as "REI 60" or "one of A, B"
    [[nodiscard]] std::string Words() const;
    /// False when the file has a rule that this program does not know, or a pattern that is no pattern
    [[nodiscard]] bool IsKnown() const { return isKnown_; }

private:
    void AddRule(const XmlElement& rule);

    using Rule = std::pair<std::function<bool(const std::string&)>, std::string>; // With its words

    std::vector<std::string> texts_; // One of them has to fit, when there are any
    std::vector<Rule> patterns_;     // One of them too
    std::vector<Rule> rules_;        // All of these
    bool isKnown_ = true;
};

/// Nothing when the element has no child with this name. Everything is allowed then.
[[nodiscard]] std::optional<IdsValue> IdsValueAt(const XmlElement& from, const char* name);

} // namespace spark3d::bim_engines
