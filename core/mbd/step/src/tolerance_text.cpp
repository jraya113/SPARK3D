#include "tolerance_text.hpp"

#include "spark3d/drawing/dimensions.hpp"

#include <algorithm>
#include <cctype>
#include <locale>
#include <sstream>
#include <string_view>
#include <utility>
#include <vector>

namespace spark3d::mbd {

namespace {

using io::MaterialCondition;

constexpr const char* kDegree = "\u00b0";
constexpr const char* kProjected = "(P)";
constexpr const char* kLargest = "MAX";
constexpr const char* kAngle = "ANGLE";
constexpr const char* kSphere = "SPHERICAL";

const char* TextOf(MaterialCondition condition) {
    return condition == MaterialCondition::Maximum ? "(M)" : condition == MaterialCondition::Least ? "(L)"
                                                                                                    : "";
}

bool IsWord(const std::string& sign) { return sign.front() != '(' && sign.front() != '['; }

/// Takes a text apart from its start.
class Reader {
public:
    explicit Reader(std::string text)
        : text_(std::move(text)) {
        Skip();
    }

    [[nodiscard]] bool AtEnd() const { return at_ == text_.size(); }

    bool Take(std::string_view sign) {
        if (!std::string_view(text_).substr(at_).starts_with(sign)) {
            return false;
        }
        const auto after = at_ + sign.size();
        const auto isLetter = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0; };
        if (isLetter(sign.back()) && after < text_.size() && isLetter(text_[after])) {
            return false; // Only the start of another word
        }
        at_ = after;
        Skip();
        return true;
    }

    bool TakeOneOf(const std::vector<std::string>& signs, std::vector<std::string>& to) {
        const auto found = std::find_if(signs.begin(), signs.end(), [&](const auto& sign) { return Take(sign); });
        if (found != signs.end()) {
            to.push_back(*found);
        }
        return found != signs.end();
    }

    bool TakeCondition(MaterialCondition& to) {
        for (const auto condition : {MaterialCondition::Maximum, MaterialCondition::Least}) {
            if (to == MaterialCondition::None && Take(TextOf(condition))) {
                to = condition;
                return true;
            }
        }
        return false;
    }

    /// Only digits with a point or a comma, and not less than zero.
    std::optional<double> TakeNumber() {
        auto end = std::min(text_.find_first_not_of("0123456789.,", at_), text_.size());
        std::string number = text_.substr(at_, end - at_);
        std::replace(number.begin(), number.end(), ',', '.');
        std::istringstream in(number);
        in.imbue(std::locale::classic());
        double value = 0.0;
        if (!(in >> value) || !in.eof()) {
            return std::nullopt;
        }
        at_ = end;
        Skip();
        return value;
    }

private:
    void Skip() { at_ = std::min(text_.find_first_not_of(' ', at_), text_.size()); }

    std::string text_;
    std::size_t at_ = 0;
};

/// What stands after the number of a tolerance. Open CASCADE writes signs with a number of their own, such
/// as "(P)20", wrong or not at all.
bool TakeRest(Reader& in, io::StepTolerance& out) {
    while (!in.AtEnd()) {
        if (in.Take(kSphere)) {
            out.sphere = true;
        } else if (!in.TakeCondition(out.condition) && !in.TakeOneOf(io::ToleranceSigns(), out.signs)) {
            return false;
        }
    }
    return true;
}

std::optional<io::StepDatum> ToDatum(const std::string& text) {
    io::StepDatum out;
    const auto end = std::min(text.find_first_of("(["), text.size());
    out.letter = text.substr(0, end);
    std::erase(out.letter, ' ');
    if (out.letter.empty()) {
        return std::nullopt;
    }
    Reader in(text.substr(end));
    while (!in.AtEnd()) {
        if (!in.TakeCondition(out.condition) && !in.TakeOneOf(io::DatumSigns(), out.signs)) {
            return std::nullopt;
        }
    }
    return out;
}

} // namespace

std::string ValueText(const io::StepTolerance& tolerance, const LengthText& length) {
    std::string out = length(tolerance.value) + TextOf(tolerance.condition);
    std::string words;
    for (const auto& sign : tolerance.signs) {
        (IsWord(sign) ? words : out) += (IsWord(sign) ? " " : "") + sign;
    }
    if (tolerance.projected) {
        out += kProjected + length(*tolerance.projected);
    }
    out += words;
    if (tolerance.largest) {
        out += " " + length(*tolerance.largest) + " " + kLargest;
    }
    if (tolerance.runoutAngle) {
        out += std::string(" ") + kAngle + " " + drawing::NumberText(*tolerance.runoutAngle, 4) + kDegree;
    }
    return tolerance.sphere ? out + " " + kSphere : out;
}

std::string DatumText(const io::StepDatum& datum, const std::string& letter, const LengthText& length) {
    std::string out = letter + TextOf(datum.condition);
    for (const auto& sign : datum.signs) {
        out += sign;
    }
    return datum.measured ? out + datum.measured->sign + length(datum.measured->value) : out;
}

std::string TargetText(const io::StepTarget& target, const std::string& letter, const LengthText& length) {
    using Kind = io::StepTarget::Kind;
    std::string out = "DATUM TARGET " + letter + std::to_string(target.number);
    if (target.kind == Kind::Circle && target.length > 0.0) {
        out += ", \u00d8" + length(target.length);
    } else if (target.kind == Kind::Line && target.length > 0.0) {
        out += ", " + length(target.length) + " LONG";
    } else if (target.kind == Kind::Rectangle && target.length > 0.0) {
        out += ", " + length(target.length) + " X " + length(target.width);
    } else if (target.kind == Kind::Area) {
        out += ", AREA";
    }
    return out;
}

std::optional<io::StepTolerance> ToFile(const drawing::GeometricTolerance& from, double unit) {
    if (!from.more.empty() || from.reach != drawing::ToleranceReach::Feature) {
        return std::nullopt; // The file still shows it and says it in words.
    }
    io::StepTolerance out;
    out.kind = static_cast<io::ToleranceKind>(from.characteristic);
    out.diameter = from.diameter;
    Reader value(from.value);
    const auto number = value.TakeNumber();
    if (!number || !TakeRest(value, out)) {
        return std::nullopt;
    }
    out.value = *number * unit;
    for (const auto& name : from.datums) {
        auto& together = out.datums.emplace_back();
        std::istringstream letters(name);
        for (std::string letter; std::getline(letters, letter, '-');) {
            auto datum = ToDatum(letter);
            if (!datum) {
                return std::nullopt;
            }
            together.push_back(std::move(*datum));
        }
        const auto isAsFirst = [&](const auto& datum) { return datum.condition == together.front().condition && datum.signs == together.front().signs; };
        if (together.empty() || !std::all_of(together.begin(), together.end(), isAsFirst)) {
            return std::nullopt; // Open CASCADE reads the signs of a datum also for those after it.
        }
    }
    return out;
}

} // namespace spark3d::mbd
