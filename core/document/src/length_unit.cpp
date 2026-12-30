#include "spark3d/document/length_unit.hpp"

#include "length_tokens.hpp"
#include "spark3d/document/command_session.hpp"
#include "spark3d/document/document_state.hpp"

#include <cmath>

namespace spark3d::document {

namespace {

using namespace length;

constexpr const char* kInchName = "in";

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

std::optional<TypedLength> ParseLength(std::string_view typed, LengthUnit unit) {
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
    if (units == 0 && tokens.size() == typedTokens && (out.isLinked || unit == LengthUnit::Millimeter)) {
        out.formula = std::string(typed);
        return out;
    }
    if (!out.isLinked && (units == 0 || (units == 1 && tokens.back().kind == Token::Kind::Unit))) {
        // One unit for everything, as in "1/2 in" or "3 + 1/4 in"
        const std::string all = Joined(tokens, tokens.size() - static_cast<std::size_t>(units));
        const std::string factor = units == 1 ? tokens.back().factor : unit == LengthUnit::Inch ? "25.4" : "1";
        out.formula = factor == "1" ? all : "(" + all + ") * " + factor;
        return out;
    }
    for (std::size_t i = 0; i < tokens.size(); ++i) {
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
    out.formula = Joined(tokens, tokens.size());
    return out;
}

} // namespace spark3d::document
