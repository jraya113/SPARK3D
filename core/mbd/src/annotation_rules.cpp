#include "spark3d/mbd/annotation_rules.hpp"

#include "spark3d/drawing/dimensions.hpp"
#include "spark3d/mbd/checks.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <iomanip>
#include <locale>
#include <sstream>

namespace spark3d::mbd {

namespace {

constexpr const char* kPlusMinus = "\u00b1";

std::string Trimmed(const std::string& text) {
    const auto isSpace = [](unsigned char c) { return std::isspace(c) != 0; };
    const auto from = std::find_if_not(text.begin(), text.end(), isSpace);
    const auto to = std::find_if_not(text.rbegin(), std::string::const_reverse_iterator(from), isSpace).base();
    return {from, to};
}

/// A number that fills the whole text, also with a comma.
std::optional<double> NumberIn(std::string text) {
    text = Trimmed(text);
    std::replace(text.begin(), text.end(), ',', '.');
    std::istringstream in(text.starts_with('+') ? text.substr(1) : text);
    in.imbue(std::locale::classic());
    double out = 0.0;
    return in >> out && in.peek() == std::char_traits<char>::eof() && std::isfinite(out) ? std::optional(out) : std::nullopt;
}

bool IsHole(RuleTarget target) {
    return target == RuleTarget::Holes || target == RuleTarget::ScrewHoles || target == RuleTarget::ThreadedHoles || target == RuleTarget::SteppedHoles;
}

const char* NameOfTarget(RuleTarget target) {
    switch (target) {
    case RuleTarget::Holes: return "holes";
    case RuleTarget::ScrewHoles: return "holes for screws";
    case RuleTarget::ThreadedHoles: return "threaded holes";
    case RuleTarget::SteppedHoles: return "holes with a counterbore or countersink";
    case RuleTarget::Shafts: return "round outer faces";
    case RuleTarget::FirstDatum: return "the first datum";
    case RuleTarget::OtherDatums: return "the other datums";
    case RuleTarget::OppositeFace: return "the face across from the first datum";
    case RuleTarget::OuterSizes: return "outer sizes";
    case RuleTarget::FlatFaces: return "flat faces";
    }
    return "";
}

} // namespace

bool CanWrite(RuleTarget target, RuleWrites writes) {
    switch (writes) {
    case RuleWrites::Size: return IsHole(target) || target == RuleTarget::Shafts || target == RuleTarget::OuterSizes;
    case RuleWrites::HoleCallout:
    case RuleWrites::Position: return IsHole(target);
    case RuleWrites::Form: return target == RuleTarget::FirstDatum || target == RuleTarget::Shafts || target == RuleTarget::FlatFaces;
    case RuleWrites::Direction: return target == RuleTarget::OtherDatums || target == RuleTarget::OppositeFace;
    case RuleWrites::Runout: return target == RuleTarget::Shafts;
    case RuleWrites::Texture: return target != RuleTarget::OuterSizes;
    }
    return false;
}

std::optional<Size> SizeFromRule(const std::string& value, double unit) {
    Size out;
    std::string text = Trimmed(value);
    if (text.empty()) {
        return out;
    }
    if (text == "exact") {
        out.tolerance = SizeTolerance::Exact;
        return out;
    }
    for (const std::string sign : {kPlusMinus, "+-", "+/-"}) {
        if (text.starts_with(sign)) {
            const auto both = NumberIn(text.substr(sign.size()));
            if (!both || *both <= 0.0) {
                return std::nullopt;
            }
            out.tolerance = SizeTolerance::Symmetric;
            out.upper = *both * unit;
            out.lower = -out.upper;
            return out;
        }
    }
    if (const auto slash = text.find('/'); slash != std::string::npos) {
        const auto first = NumberIn(text.substr(0, slash));
        const auto second = NumberIn(text.substr(slash + 1));
        if (!first || !second || *first == *second) {
            return std::nullopt;
        }
        out.tolerance = SizeTolerance::Deviation;
        out.upper = std::max(*first, *second) * unit;
        out.lower = std::min(*first, *second) * unit;
        return out;
    }
    if (FitLimits(text, 20.0)) {
        out.tolerance = SizeTolerance::Fit;
        out.fit = text;
        return out;
    }
    return std::nullopt;
}

std::string ProblemOf(const AnnotationRule& rule) {
    if (!(rule.from >= 0.0) || !(rule.to >= 0.0) || !std::isfinite(rule.from) || !std::isfinite(rule.to) || (rule.to > 0.0 && rule.to <= rule.from)) {
        return "The range has to go from a smaller to a larger size";
    }
    if (!CanWrite(rule.target, rule.writes)) {
        return "This kind of annotation does not go with what the rule is for";
    }
    switch (rule.writes) {
    case RuleWrites::Size:
    case RuleWrites::HoleCallout:
        return SizeFromRule(rule.value, 1.0) ? "" : "Write a tolerance such as H7, +0.2/0, or " + std::string(kPlusMinus) + "0.1, or nothing for the general tolerance";
    case RuleWrites::Texture:
        return Trimmed(rule.value).empty() ? "Write a texture such as Ra 3.2" : "";
    case RuleWrites::Position:
        if (rule.value == kByScrew) {
            return "";
        }
        [[fallthrough]];
    default: {
        const auto value = ToleranceValue(rule.value);
        return value && *value > 0.0 ? "" : "Write the width of the tolerance, such as 0.1";
    }
    }
}

std::string Describe(const AnnotationRule& rule, bool isInch) {
    std::string out = NameOfTarget(rule.target);
    const auto number = [](double value) { return drawing::NumberText(value, 4); };
    const char* unit = isInch ? " in" : " mm";
    if (rule.from > 0.0 && rule.to > 0.0) {
        out += ", more than " + number(rule.from) + " and up to " + number(rule.to) + unit;
    } else if (rule.to > 0.0) {
        out += ", up to " + number(rule.to) + unit;
    } else if (rule.from > 0.0) {
        out += ", more than " + number(rule.from) + unit;
    }
    return out;
}

std::string VersionOf(const RuleSet& set) {
    auto rules = set;
    rules.name.clear();
    rules.about.clear();
    std::uint64_t hash = 0xcbf29ce484222325U; // FNV-1a, the same on every computer
    for (const char c : Serialize(rules)) {
        hash = (hash ^ static_cast<unsigned char>(c)) * 0x100000001b3U;
    }
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::hex << std::setw(16) << std::setfill('0') << hash;
    return out.str();
}

bool IsOutOfDate(const AnnotationSet& set, const RuleSet& rules) {
    return !set.rulesVersion.empty() && set.rules == rules.name && set.rulesVersion != VersionOf(rules);
}

void NameRules(AnnotationSet& set, const RuleSet& rules) {
    set.rules = rules.name;
    set.rulesVersion = VersionOf(rules);
}

void ApplySettings(AnnotationSet& set, const RuleSet& rules) {
    set.standard = rules.standard;
    set.general = rules.general;
    set.byDecimals = rules.byDecimals;
    NameRules(set, rules);
    std::istringstream lines(rules.notes);
    for (std::string line; std::getline(lines, line);) {
        const bool isThere = ("\n" + set.notes + "\n").find("\n" + line + "\n") != std::string::npos;
        if (!Trimmed(line).empty() && !isThere) {
            set.notes += (set.notes.empty() ? "" : "\n") + line;
        }
    }
}

} // namespace spark3d::mbd
