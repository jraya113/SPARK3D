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
constexpr const char* kUneven = "(U)";
constexpr const char* kRound = "\u00d8";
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

/// What stands after the stroke of "0.1/25 X 25".
bool TakeEach(Reader& in, io::StepTolerance& out) {
    io::StepUnitArea each;
    each.circle = in.Take(kRound);
    const auto length = in.TakeNumber();
    const auto width = length && !each.circle && in.Take("X") ? in.TakeNumber() : std::optional(0.0);
    if (!length || !width) {
        return false;
    }
    each.length = *length;
    each.width = *width;
    out.each = each;
    return true;
}

/// What stands after the number of a tolerance.
bool TakeRest(Reader& in, io::StepTolerance& out) {
    if (in.Take("/") && !TakeEach(in, out)) {
        return false;
    }
    while (!in.AtEnd()) {
        if (in.Take(kSphere)) {
            out.sphere = true;
        } else if (in.Take(kProjected)) {
            out.projected = in.TakeNumber();
            if (!out.projected) {
                return false;
            }
        } else if (in.Take(kUneven)) {
            out.outside = in.TakeNumber();
            if (!out.outside) {
                return false;
            }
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
    std::string out = length(tolerance.value);
    if (const auto& each = tolerance.each) {
        out += std::string("/") + (each->circle ? kRound : "") + length(each->length) + (each->width > 0.0 ? " X " + length(each->width) : "");
        out += tolerance.condition == MaterialCondition::None ? "" : " ";
    }
    out += TextOf(tolerance.condition);
    std::string words;
    for (const auto& sign : tolerance.signs) {
        (IsWord(sign) ? words : out) += (IsWord(sign) ? " " : "") + sign;
    }
    if (tolerance.projected) {
        out += kProjected + length(*tolerance.projected);
    }
    if (tolerance.outside) {
        out += kUneven + length(*tolerance.outside);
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

namespace {

/// One row of a frame, which is a tolerance or one of its further rows
template <typename Row>
std::optional<io::StepTolerance> RowToFile(const Row& from, drawing::Characteristic characteristic, double unit) {
    io::StepTolerance out;
    out.kind = static_cast<io::ToleranceKind>(characteristic);
    out.diameter = from.diameter;
    Reader value(from.value);
    const auto number = value.TakeNumber();
    if (!number || !TakeRest(value, out)) {
        return std::nullopt;
    }
    out.value = *number * unit;
    for (auto* length : {&out.projected, &out.outside}) {
        *length = *length ? std::optional(**length * unit) : std::nullopt;
    }
    if (out.each) {
        out.each->length *= unit;
        out.each->width *= unit;
    }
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

/// A further row is written without Open CASCADE, which has only the plain ones.
bool IsPlain(const io::StepTolerance& row) {
    const auto isPlain = [](const auto& together) { return std::all_of(together.begin(), together.end(), [](const auto& datum) { return datum.signs.empty(); }); };
    return row.signs.empty() && !row.sphere && !row.each && !row.outside && !row.projected && std::all_of(row.datums.begin(), row.datums.end(), isPlain);
}

} // namespace

std::optional<io::StepTolerance> ToFile(const drawing::GeometricTolerance& from, double unit) {
    auto out = RowToFile(from, from.characteristic, unit);
    for (std::size_t i = 0; out && i < from.more.size(); ++i) {
        auto row = RowToFile(from.more[i], from.more[i].characteristic.value_or(from.characteristic), unit);
        if (!row || !IsPlain(*row)) {
            return std::nullopt;
        }
        row->hasOwnSign = from.more[i].characteristic.has_value();
        out->more.push_back(std::move(*row));
    }
    if (out) {
        out->allAround = from.reach == drawing::ToleranceReach::AllAround;
        out->allOver = from.reach == drawing::ToleranceReach::AllOver;
    }
    return out;
}

std::optional<io::StepTarget> TargetFromText(const std::string& text, double unit) {
    constexpr std::string_view kTarget = "DATUM TARGET ";
    if (!text.starts_with(kTarget) || text.find('\n') != std::string::npos) {
        return std::nullopt;
    }
    io::StepTarget out;
    const auto digits = text.find_first_of("0123456789", kTarget.size());
    const auto end = std::min(text.find(',', kTarget.size()), text.size());
    if (digits == std::string::npos || digits == kTarget.size() || digits >= end || end - digits > 4) {
        return std::nullopt;
    }
    out.letter = text.substr(kTarget.size(), digits - kTarget.size());
    for (const char c : text.substr(digits, end - digits)) {
        if (std::isdigit(static_cast<unsigned char>(c)) == 0) {
            return std::nullopt;
        }
        out.number = out.number * 10 + (c - '0');
    }
    if (end == text.size()) {
        return out;
    }
    Reader in(text.substr(end + 1));
    const bool isRound = in.Take(kRound);
    const auto length = in.TakeNumber();
    if (!length) {
        return std::nullopt; // An area has an outline, which the text does not say.
    }
    out.length = *length * unit;
    if (isRound) {
        out.kind = io::StepTarget::Kind::Circle;
    } else if (in.Take("LONG")) {
        out.kind = io::StepTarget::Kind::Line;
    } else if (const auto width = in.Take("X") ? in.TakeNumber() : std::nullopt) {
        out.kind = io::StepTarget::Kind::Rectangle;
        out.width = *width * unit;
    } else {
        return std::nullopt;
    }
    return in.AtEnd() ? std::optional(out) : std::nullopt;
}

} // namespace spark3d::mbd
