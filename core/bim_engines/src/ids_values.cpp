#include "ids_values.hpp"

#include "spark3d/package/xml_reader.hpp"

#include <algorithm>
#include <cmath>
#include <memory>
#include <regex>
#include <utility>

namespace spark3d::bim_engines {

namespace {

constexpr std::size_t kLongestMatched = 500; // std::regex needs much of the stack for long texts.

/// Letters and not bytes, so that "ü" counts once
std::size_t LengthOf(const std::string& text) {
    return static_cast<std::size_t>(std::count_if(text.begin(), text.end(), [](char c) { return (static_cast<unsigned char>(c) & 0xC0U) != 0x80U; }));
}

/// Numbers are the same when they differ by no more than IDS allows.
bool IsSame(const std::string& wanted, const std::string& value) {
    if (wanted == value) {
        return true;
    }
    const auto a = package::ToNumber(wanted);
    const auto b = package::ToNumber(value);
    if (a && b) {
        return std::abs(*a - *b) <= (std::abs(*a) * 1e-6 + 1e-6) * (1.0 + 1e-9);
    }
    return false;
}

} // namespace

IdsValue::IdsValue(const XmlElement& holder) {
    if (const auto* restriction = holder.Child("restriction")) {
        for (const auto& rule : restriction->children) {
            AddRule(rule);
        }
    } else if (const auto* simple = holder.Child("simpleValue")) {
        texts_.push_back(simple->text);
    } else {
        isKnown_ = false;
    }
}

void IdsValue::AddRule(const XmlElement& rule) {
    const std::string text = rule.Attribute("value");
    if (rule.name == "enumeration") {
        texts_.push_back(text);
        return;
    }
    if (rule.name == "annotation") {
        return;
    }
    if (rule.name == "pattern") {
        try {
            const auto pattern = std::make_shared<const std::regex>(text, std::regex::ECMAScript);
            patterns_.emplace_back([pattern](const std::string& value) { return value.size() <= kLongestMatched && std::regex_match(value, *pattern); },
                                   "of the form " + text);
        } catch (const std::regex_error&) {
            isKnown_ = false;
        }
        return;
    }
    const auto limit = package::ToNumber(text);
    const auto number = [&](bool (*compare)(double, double), const char* words) {
        const auto fits = [compare, to = limit.value_or(0.0)](const std::string& value) {
            const auto read = package::ToNumber(value);
            return read && compare(*read, to);
        };
        rules_.emplace_back(fits, words + text);
    };
    const auto length = [&](bool (*compare)(double, double), const char* words) {
        const auto fits = [compare, to = limit.value_or(0.0)](const std::string& value) { return compare(static_cast<double>(LengthOf(value)), to); };
        rules_.emplace_back(fits, words + text + " letters");
    };
    const auto least = [](double a, double b) { return a >= b - std::abs(b) * 1e-9; };
    const auto most = [](double a, double b) { return a <= b + std::abs(b) * 1e-9; };
    if (!limit) {
        isKnown_ = false;
    } else if (rule.name == "minInclusive") {
        number(least, "at least ");
    } else if (rule.name == "maxInclusive") {
        number(most, "at most ");
    } else if (rule.name == "minExclusive") {
        number([](double a, double b) { return a > b; }, "more than ");
    } else if (rule.name == "maxExclusive") {
        number([](double a, double b) { return a < b; }, "less than ");
    } else if (rule.name == "minLength") {
        length(least, "at least ");
    } else if (rule.name == "maxLength") {
        length(most, "at most ");
    } else if (rule.name == "length") {
        length([](double a, double b) { return a == b; }, "");
    } else {
        isKnown_ = false;
    }
}

bool IdsValue::Allows(const std::string& value) const {
    const bool isOne = texts_.empty() || std::any_of(texts_.begin(), texts_.end(), [&](const auto& text) { return IsSame(text, value); });
    const auto fits = [&](const auto& rule) { return rule.first(value); };
    return isOne && (patterns_.empty() || std::any_of(patterns_.begin(), patterns_.end(), fits)) && std::all_of(rules_.begin(), rules_.end(), fits);
}

std::string IdsValue::Words() const {
    std::string out = texts_.size() > 1 ? "one of " : "";
    for (const auto& text : texts_) {
        out += (&text == &texts_.front() ? "" : ", ") + text;
    }
    for (const auto& pattern : patterns_) {
        out += (&pattern != &patterns_.front() ? " or " : out.empty() ? "" : " and ") + pattern.second;
    }
    for (const auto& rule : rules_) {
        out += (out.empty() ? "" : " and ") + rule.second;
    }
    return out;
}

std::optional<IdsValue> IdsValueAt(const XmlElement& from, const char* name) {
    const auto* child = from.Child(name);
    return child ? std::optional<IdsValue>(*child) : std::nullopt;
}

} // namespace spark3d::bim_engines
