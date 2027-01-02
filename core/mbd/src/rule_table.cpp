#include "spark3d/mbd/rule_table.hpp"

#include "spark3d/drawing/dimensions.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace spark3d::mbd {

namespace {

using Row = std::vector<std::string>;

constexpr const char* kTitle = "Annotation rules";
constexpr const char* kFirstHeading = "For";
constexpr const char* kByDecimals = "By the number of decimals";
constexpr const char* kAsme = "ASME Y14.5-2018";
constexpr std::array<const char*, 4> kDecimals{"X \u00b1", "X.X \u00b1", "X.XX \u00b1", "X.XXX \u00b1"};
constexpr std::array kWritings{RuleWrites::Size, RuleWrites::HoleCallout, RuleWrites::Position, RuleWrites::Form, RuleWrites::Direction, RuleWrites::Runout, RuleWrites::Texture};
constexpr std::size_t kTargetCount = static_cast<std::size_t>(RuleTarget::FlatFaces) + 1;
constexpr std::size_t kMostRules = 1000;

/// As short as it can be while it stays the same number
std::string TextOf(double value) {
    std::array<char, 32> text{};
    const auto end = std::to_chars(text.data(), text.data() + text.size(), value).ptr;
    return {text.data(), end};
}

std::string TextOf(GeneralTolerance value) {
    return value == GeneralTolerance::None ? "None" : value == GeneralTolerance::ByDecimals ? kByDecimals
                                                                                            : GeneralToleranceText(value);
}

std::string Trimmed(const std::string& text) {
    constexpr const char* kSpaces = " \t\r\n";
    const auto from = text.find_first_not_of(kSpaces);
    return from == std::string::npos ? std::string() : text.substr(from, text.find_last_not_of(kSpaces) - from + 1);
}

std::string CellOf(const Row& row, std::size_t column) { return column < row.size() ? Trimmed(row[column]) : std::string(); }

bool IsSame(const std::string& a, const std::string& b) {
    const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; };
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [&](char x, char y) { return lower(x) == lower(y); });
}

/// 0 for an empty cell. A comma can stand for the point.
double NumberOf(std::string text) {
    if (text.empty()) {
        return 0.0;
    }
    std::replace(text.begin(), text.end(), ',', '.');
    double value = 0.0;
    const auto* const end = text.data() + text.size();
    const auto read = std::from_chars(text.data(), end, value);
    if (read.ec != std::errc() || read.ptr != end || !std::isfinite(value) || value < 0.0) {
        throw std::runtime_error("\"" + text + "\" is not a number from 0 up");
    }
    return value;
}

/// Takes the lines above the rules, by the name in their first cell.
class SetReader {
public:
    void Read(const Row& row) {
        const auto name = CellOf(row, 0);
        const auto value = CellOf(row, 1);
        if (IsSame(name, kTitle)) {
            set_.name = value;
        } else if (IsSame(name, "About")) {
            set_.about = value;
        } else if (IsSame(name, "Unit")) {
            if (!IsSame(value, "mm") && !IsSame(value, "in")) {
                throw std::runtime_error("the unit has to be mm or in");
            }
            set_.isInch = IsSame(value, "in");
        } else if (IsSame(name, "Standard")) {
            if (!IsSame(value, kAsme) && !IsSame(value, "ASME") && !IsSame(value, "ISO")) {
                throw std::runtime_error("the standard has to be ASME or ISO");
            }
            set_.standard = IsSame(value, "ISO") ? drawing::DimensionStandard::Iso : drawing::DimensionStandard::Asme;
        } else if (IsSame(name, "General tolerance")) {
            ReadGeneral(value);
        } else if (IsSame(name, "Angles \u00b1")) {
            set_.byDecimals.angle = NumberOf(value);
        } else if (IsSame(name, "Note")) {
            set_.notes += (set_.notes.empty() ? "" : "\n") + value;
        } else {
            ReadDecimals(name, value);
        }
    }

    /// The unit can stand below the values that need it.
    [[nodiscard]] RuleSet Done() {
        for (std::size_t i = 0; i < lengths_.size(); ++i) {
            constexpr double kSteps = 1.0e9; // Without the noise of inches
            set_.byDecimals.lengths[i] = std::round(lengths_[i] * (set_.isInch ? 25.4 : 1.0) * kSteps) / kSteps;
        }
        return std::move(set_);
    }

private:
    void ReadGeneral(const std::string& value) {
        const auto known = std::find_if(kGeneralTolerances.begin(), kGeneralTolerances.end(), [&](auto each) { return IsSame(value, TextOf(each)); });
        if (known == kGeneralTolerances.end()) {
            throw std::runtime_error("there is no general tolerance \"" + value + "\"");
        }
        set_.general = *known;
    }
    void ReadDecimals(const std::string& name, const std::string& value) {
        const auto at = std::find_if(kDecimals.begin(), kDecimals.end(), [&](const char* each) { return IsSame(name, each); });
        if (at == kDecimals.end()) {
            throw std::runtime_error("\"" + name + "\" is not known here");
        }
        lengths_[static_cast<std::size_t>(at - kDecimals.begin())] = NumberOf(value);
    }

    RuleSet set_;
    std::array<double, kDecimals.size()> lengths_{};
};

AnnotationRule RuleOf(const Row& row) {
    AnnotationRule out;
    const auto wanted = CellOf(row, 0);
    std::optional<RuleTarget> target;
    for (std::size_t i = 0; i < kTargetCount; ++i) {
        if (IsSame(wanted, NameOf(static_cast<RuleTarget>(i)))) {
            target = static_cast<RuleTarget>(i);
        }
    }
    if (!target) {
        throw std::runtime_error("no rule can be for \"" + wanted + "\"");
    }
    out.target = *target;
    out.from = NumberOf(CellOf(row, 1));
    out.to = NumberOf(CellOf(row, 2));
    const auto what = CellOf(row, 3);
    const auto writes = std::find_if(kWritings.begin(), kWritings.end(), [&](auto each) { return CanWrite(*target, each) && IsSame(what, NameOf(*target, each)); });
    if (writes == kWritings.end()) {
        throw std::runtime_error("a rule for \"" + NameOf(*target) + "\" cannot write \"" + what + "\"");
    }
    out.writes = *writes;
    out.value = CellOf(row, kRuleValueColumn);
    if (const auto problem = ProblemOf(out); !problem.empty()) {
        throw std::runtime_error(problem);
    }
    return out;
}

} // namespace

std::string NameOf(RuleTarget target) {
    switch (target) {
    case RuleTarget::Holes: return "All holes";
    case RuleTarget::ScrewHoles: return "Holes for screws";
    case RuleTarget::ThreadedHoles: return "Threaded holes";
    case RuleTarget::SteppedHoles: return "Holes with a counterbore or countersink";
    case RuleTarget::Shafts: return "Round outer faces";
    case RuleTarget::FirstDatum: return "First datum";
    case RuleTarget::OtherDatums: return "Other datums";
    case RuleTarget::OppositeFace: return "Face across from the first datum";
    case RuleTarget::OuterSizes: return "Outer sizes of the part";
    case RuleTarget::FlatFaces: return "All flat faces";
    }
    return {};
}

std::string NameOf(RuleTarget target, RuleWrites writes) {
    switch (writes) {
    case RuleWrites::Size: return target == RuleTarget::OuterSizes ? "Size" : "Diameter";
    case RuleWrites::HoleCallout: return "Hole callout";
    case RuleWrites::Position: return "Position";
    case RuleWrites::Form: return target == RuleTarget::Shafts ? "Cylindricity" : target == RuleTarget::FirstDatum ? "Flatness or cylindricity"
                                                                                                                   : "Flatness";
    case RuleWrites::Direction: return target == RuleTarget::OppositeFace ? "Parallelism" : "Perpendicularity";
    case RuleWrites::Runout: return "Runout";
    case RuleWrites::Texture: return "Surface texture";
    }
    return {};
}

std::vector<Row> RuleTable(const RuleSet& set) {
    std::vector<Row> out{{kTitle, set.name, "", "", ""},
                         {"About", set.about},
                         {"Unit", set.isInch ? "in" : "mm"},
                         {"Standard", set.standard == drawing::DimensionStandard::Iso ? "ISO" : kAsme},
                         {"General tolerance", TextOf(set.general)}};
    if (set.byDecimals != DecimalTolerances{}) {
        for (std::size_t i = 0; i < kDecimals.size(); ++i) {
            out.push_back({kDecimals[i], drawing::NumberText(set.byDecimals.lengths[i] / (set.isInch ? 25.4 : 1.0), 9)});
        }
        out.push_back({"Angles \u00b1", TextOf(set.byDecimals.angle)});
    }
    std::istringstream notes(set.notes);
    for (std::string line; std::getline(notes, line);) {
        out.push_back({"Note", line});
    }
    out.emplace_back();
    out.push_back({kFirstHeading, "More than", "Up to", "Write", "Value"});
    for (const auto& rule : set.rules) {
        out.push_back({NameOf(rule.target), rule.from > 0.0 ? TextOf(rule.from) : "", rule.to > 0.0 ? TextOf(rule.to) : "", NameOf(rule.target, rule.writes), rule.value});
    }
    return out;
}

kernel::Result<RuleSet> RulesFromTable(const std::vector<Row>& rows) {
    using Read = kernel::Result<RuleSet>;
    if (rows.empty() || !IsSame(CellOf(rows.front(), 0), kTitle) || CellOf(rows.front(), 1).empty()) {
        return Read::Failure("This is not a table of annotation rules. Its first row has to be \"Annotation rules\" and their name");
    }
    SetReader head;
    std::vector<AnnotationRule> rules;
    bool isBelow = false; // The headings
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const auto& row = rows[i];
        if (std::all_of(row.begin(), row.end(), [](const auto& cell) { return Trimmed(cell).empty(); })) {
            continue;
        }
        try {
            if (isBelow) {
                rules.push_back(RuleOf(row));
            } else if (IsSame(CellOf(row, 0), kFirstHeading)) {
                isBelow = true;
            } else {
                head.Read(row);
            }
        } catch (const std::runtime_error& e) {
            return Read::Failure("Row " + std::to_string(i + 1) + ": " + e.what());
        }
        if (rules.size() > kMostRules) {
            return Read::Failure("These are too many rules");
        }
    }
    if (!isBelow) {
        return Read::Failure("The table has no row with the headings For, More than, Up to, Write and Value");
    }
    auto set = head.Done();
    set.rules = std::move(rules);
    return Read::Success(std::move(set));
}

} // namespace spark3d::mbd
