#include "spark3d/document/length_unit.hpp"

#include "length_formula.hpp"
#include "length_tokens.hpp"
#include "spark3d/document/command_session.hpp"
#include "spark3d/document/document_state.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <utility>

namespace spark3d::document {

namespace {

using namespace length;

constexpr const char* kInchName = "in";
constexpr const char* kInchFactor = "25.4";

using Tokens = std::vector<Token>;

/// Turns the units into factors without knowing more about the formula.
void ReplaceUnits(Tokens& tokens) {
    for (std::size_t i = 1; i < tokens.size(); ++i) {
        if (tokens[i].kind != Token::Kind::Unit) {
            continue;
        }
        // "1/2 in" is half an inch, but "width / 2 in" is a width divided by 2 inches.
        std::size_t from = i - 1;
        if (tokens[from].kind != Token::Kind::Number) {
            tokens[i].text = std::string("*") + tokens[i].factor; // After a parenthesis
            continue;
        }
        if (from >= 2 && tokens[from - 1].text == "/" && tokens[from - 2].kind == Token::Kind::Number) {
            from -= 2;
        }
        tokens[from].text.insert(0, "(");
        tokens[i].text = std::string("*") + tokens[i].factor + ")";
    }
}

/// Turns the units into factors, and gives numbers without one the unit of the document. False when the formula
/// has something in it that this does not know.
bool FitUnits(Tokens& tokens, LengthUnit unit, const KindOfName& kindOf) {
    const auto found = FindBareLengths(tokens, kindOf);
    if (!found.isKnown) {
        return false;
    }
    for (const auto& number : found.withUnit) {
        auto& symbol = tokens[number.last];
        const bool isMillimeter = std::string_view(symbol.factor) == "1";
        const bool needsBrackets = !isMillimeter || (number.first + 1 != number.last && tokens[number.first].text != "(");
        if (needsBrackets) {
            tokens[number.first].text.insert(0, "(");
            symbol.text = (isMillimeter ? std::string() : std::string("*") + symbol.factor) + ")";
        } else {
            symbol.text.clear();
        }
    }
    if (unit == LengthUnit::Inch) {
        for (auto number = found.bare.rbegin(); number != found.bare.rend(); ++number) { // From the inside out
            tokens[number->first].text.insert(0, "(");
            for (int i = 0; i < number->power; ++i) {
                tokens[number->last].text += std::string("*") + kInchFactor;
            }
            tokens[number->last].text += ")";
        }
    }
    return true;
}

bool HasName(const Tokens& tokens) {
    return std::any_of(tokens.begin(), tokens.end(), [](const Token& token) { return token.kind == Token::Kind::Name; });
}

/// Whether this is a number, or a fraction such as 3/8.
bool IsShort(const Tokens& tokens) {
    return (tokens.size() == 1 || (tokens.size() == 3 && tokens[1].text == "/")) && tokens.front().kind == Token::Kind::Number &&
           tokens.back().kind == Token::Kind::Number;
}

/// Whether the first bracket closes at the very end.
bool IsBracketed(const Tokens& tokens) {
    int open = 0;
    for (std::size_t i = 0; i < tokens.size(); ++i) {
        open += tokens[i].text == "(" ? 1 : tokens[i].text == ")" ? -1 : 0;
        if (open == 0) {
            return i > 0 && i + 1 == tokens.size();
        }
    }
    return false;
}

/// Without the brackets around everything.
Tokens Bare(Tokens tokens) {
    while (IsBracketed(tokens)) {
        tokens = Tokens(tokens.begin() + 1, tokens.end() - 1);
    }
    return tokens;
}

/// Without "* factor" at the end, or nothing when that is not all that is done to a single value.
std::optional<Tokens> WithoutFactor(Tokens tokens, std::string_view factor) {
    tokens = Bare(std::move(tokens));
    if (tokens.size() < 3 || tokens.back().text != factor || tokens[tokens.size() - 2].text != "*") {
        return std::nullopt;
    }
    tokens.resize(tokens.size() - 2);
    const bool isLong = tokens.size() > 2 && tokens[tokens.size() - 2].text == "*" && tokens.back().text == factor;
    return IsShort(tokens) || IsBracketed(tokens) || isLong ? std::optional(std::move(tokens)) : std::nullopt;
}

/// "1/8" and not "1 / 8", so that it reads as one number.
std::string ShortText(const Tokens& tokens) {
    if (!IsShort(tokens)) {
        return Joined(tokens, tokens.size());
    }
    std::string out;
    for (const auto& token : tokens) {
        out += token.text;
    }
    return out;
}

/// The inches in "(1/8 * 25.4)" or "(1 + 2) * 25.4", as ParseLength writes them.
std::optional<std::string> InchesIn(const Tokens& tokens) {
    const auto inches = WithoutFactor(tokens, kInchFactor);
    return inches && (IsShort(*inches) || IsBracketed(*inches)) ? std::optional(ShortText(*inches)) : std::nullopt;
}

/// "1" for 25.4, when that takes few digits.
std::optional<std::string> ShortInches(const Tokens& tokens) {
    if (tokens.size() != 1 || tokens.front().kind != Token::Kind::Number) {
        return std::nullopt;
    }
    const double inches = std::strtod(tokens.front().text.c_str(), nullptr) / 25.4;
    const double rounded = std::round(inches * 1.0e6) / 1.0e6;
    if (std::abs(rounded - inches) > 1.0e-12 * std::max(1.0, std::abs(inches))) {
        return std::nullopt;
    }
    char text[64];
    std::snprintf(text, sizeof text, "%.12g", rounded);
    std::string out = text;
    std::replace(out.begin(), out.end(), ',', '.');
    return out;
}

/// The text of a length in a formula, with its unit.
std::string WithUnit(const Tokens& tokens, LengthUnit unit) {
    if (const auto inches = InchesIn(tokens)) {
        return *inches + " in";
    }
    if (unit == LengthUnit::Millimeter) {
        return Joined(tokens, tokens.size());
    }
    if (const auto inches = ShortInches(tokens)) {
        return *inches + " in";
    }
    const Tokens bare = Bare(tokens);
    return (IsShort(bare) ? ShortText(bare) : "(" + Joined(bare, bare.size()) + ")") + " mm";
}

/// The text of an area, or of a higher power of a length, for a document in inches.
std::string PowerWithUnit(const Tokens& tokens, int power) {
    std::optional<Tokens> inches = tokens;
    for (int i = 0; i < power && inches; ++i) {
        inches = WithoutFactor(*inches, kInchFactor);
    }
    if (inches) {
        return ShortText(*inches); // Without a unit, it is read as inches again.
    }
    Tokens rest = tokens;
    for (int i = 1; i < power; ++i) {
        rest = WithoutFactor(rest, "1").value_or(rest);
    }
    std::string out = WithUnit(rest, LengthUnit::Inch);
    if (out.ends_with(" in")) { // Only the first of the lengths would be in inches.
        rest = Bare(rest);
        out = (IsShort(rest) ? ShortText(rest) : "(" + Joined(rest, rest.size()) + ")") + " mm";
    }
    for (int i = 1; i < power; ++i) {
        out += " * 1 mm";
    }
    return out;
}

/// Writes a formula with a unit at each plain number that is a length, also at those inside another one.
class FormulaWriter {
public:
    FormulaWriter(const Tokens& tokens, const std::vector<BareLength>& bare, LengthUnit unit)
        : tokens_(tokens),
          bare_(bare),
          unit_(unit) {}

    [[nodiscard]] Tokens Write() { return Range(0, tokens_.size()); }
    [[nodiscard]] bool IsChanged() const { return isChanged_; }

private:
    /// The tokens from `first` up to `end`, with the numbers from `next_` on that lie in there.
    Tokens Range(std::size_t first, std::size_t end) {
        Tokens out;
        const auto copy = [&](std::size_t to) {
            out.insert(out.end(), tokens_.begin() + static_cast<std::ptrdiff_t>(first), tokens_.begin() + static_cast<std::ptrdiff_t>(to));
        };
        while (next_ < bare_.size() && bare_[next_].first < end) {
            const auto number = bare_[next_++];
            copy(number.first);
            const Tokens part = Range(number.first, number.last + 1);
            first = number.last + 1;
            if (number.power > 1 && unit_ == LengthUnit::Millimeter) {
                out.insert(out.end(), part.begin(), part.end()); // Right as it is
                continue;
            }
            // Not a number any more, because a unit behind a second one means something else.
            out.push_back({Token::Kind::Other, number.power > 1 ? PowerWithUnit(part, number.power) : WithUnit(part, unit_)});
            isChanged_ = isChanged_ || out.back().text != Joined(part, part.size());
        }
        copy(end);
        return out;
    }

    const Tokens& tokens_;
    const std::vector<BareLength>& bare_;
    LengthUnit unit_;
    std::size_t next_ = 0;
    bool isChanged_ = false;
};

} // namespace

double MillimetersIn(LengthUnit unit) {
    return unit == LengthUnit::Inch ? 25.4 : 1.0;
}

const char* SymbolOf(LengthUnit unit) {
    return unit == LengthUnit::Inch ? "in" : "mm";
}

LengthUnit UnitOf(const ICommandSession& session) {
    return session.Record(kLengthUnitRecord) == kInchName ? LengthUnit::Inch : LengthUnit::Millimeter;
}

LengthUnit UnitOf(const std::map<std::string, std::string>& records) {
    const auto record = records.find(std::string(kLengthUnitRecord));
    return record != records.end() && record->second == kInchName ? LengthUnit::Inch : LengthUnit::Millimeter;
}

CommandResult SetUnit(ICommandSession& session, LengthUnit unit) {
    return session.SetRecord(kLengthUnitRecord, unit == LengthUnit::Inch ? kInchName : "");
}

void SetUnit(DocumentState& state, LengthUnit unit) {
    if (unit == LengthUnit::Inch) {
        state.records[std::string(kLengthUnitRecord)] = kInchName;
    } else {
        state.records.erase(std::string(kLengthUnitRecord));
    }
}

int DecimalsFor(double mm, LengthUnit unit, int decimalsInMm) {
    if (unit == LengthUnit::Millimeter) {
        return decimalsInMm;
    }
    const double parts = mm / 25.4 * 64.0;
    return std::abs(parts - std::round(parts)) < 1.0e-6 ? 6 : decimalsInMm + 1;
}

std::optional<TypedLength> ParseLength(std::string_view typed, LengthUnit unit, const KindOfName& kindOf) {
    auto tokens = Split(typed);
    if (tokens.empty()) {
        return std::nullopt;
    }
    // "width mm" only repeats what the formula gives anyway.
    if (tokens.size() == 2 && tokens[0].kind == Token::Kind::Name && tokens[1].text == SymbolOf(unit)) {
        return TypedLength{tokens[0].text, true, false};
    }
    const std::size_t typedTokens = tokens.size();
    JoinMixedNumbers(tokens);
    int units = 0;
    TypedLength out;
    for (const auto& token : tokens) {
        units += token.kind == Token::Kind::Unit ? 1 : 0;
        out.isLinked = out.isLinked || token.kind == Token::Kind::Name;
    }
    out.hasUnits = units > 0;
    if (units == 0 && tokens.size() == typedTokens && unit == LengthUnit::Millimeter) {
        out.formula = std::string(typed);
        return out;
    }
    if (!out.isLinked && (units == 0 || (units == 1 && tokens.back().kind == Token::Kind::Unit))) {
        // One unit for everything, as in "1/2 in" or "3 + 1/4 in"
        const std::string all = Joined(tokens, tokens.size() - static_cast<std::size_t>(units));
        const std::string factor = units == 1 ? tokens.back().factor : unit == LengthUnit::Inch ? kInchFactor : "1";
        out.formula = factor == "1" ? all : "(" + all + ") * " + factor;
        return out;
    }
    if (!FitUnits(tokens, unit, kindOf)) {
        if (units == 0 && tokens.size() == typedTokens) {
            out.formula = std::string(typed);
            return out;
        }
        ReplaceUnits(tokens);
    }
    out.formula = Joined(tokens, tokens.size());
    return out;
}

std::optional<std::string> ShownFormula(std::string_view formula, LengthUnit unit, const KindOfName& kindOf) {
    auto tokens = Split(formula);
    if (!HasName(tokens)) {
        return std::nullopt;
    }
    const auto found = FindBareLengths(tokens, kindOf);
    if (found.bare.empty()) {
        return std::string(formula); // It means the same in every unit.
    }
    FormulaWriter writer(tokens, found.bare, unit);
    const Tokens out = writer.Write();
    return writer.IsChanged() ? Joined(out, out.size()) : std::string(formula);
}

} // namespace spark3d::document
