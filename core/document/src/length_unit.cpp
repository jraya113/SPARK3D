#include "spark3d/document/length_unit.hpp"

#include "spark3d/document/command_session.hpp"
#include "spark3d/document/document_state.hpp"

#include <array>
#include <cctype>
#include <cmath>
#include <vector>

namespace spark3d::document {

namespace {

constexpr const char* kInchName = "in";

struct Symbol {
    std::string_view text;
    const char* factor;
};

// Longer names first, so that "inches" is not read as "in".
constexpr std::array kSymbols{
    Symbol{"inches", "25.4"}, Symbol{"inch", "25.4"}, Symbol{"in", "25.4"}, Symbol{"\"", "25.4"},
    Symbol{"feet", "304.8"},  Symbol{"ft", "304.8"},  Symbol{"mm", "1"},    Symbol{"cm", "10"},
};

bool IsDigit(char c) {
    return std::isdigit(static_cast<unsigned char>(c)) != 0;
}

bool IsNameStart(char c) {
    return std::isalpha(static_cast<unsigned char>(c)) != 0 || c == '_';
}

bool IsNamePart(char c) {
    return IsNameStart(c) || IsDigit(c);
}

struct Token {
    enum class Kind { Number,
                      Unit,
                      Name,     // A parameter
                      Function, // Or a constant
                      Other };
    Kind kind = Kind::Other;
    std::string text;
    const char* factor = nullptr; // Of a unit
};

std::vector<Token> Split(std::string_view text) {
    std::vector<Token> out;
    std::size_t i = 0;
    while (i < text.size()) {
        const char c = text[i];
        std::size_t end = i + 1;
        if (std::isspace(static_cast<unsigned char>(c)) != 0) {
            i = end;
            continue;
        }
        if (IsDigit(c) || (c == '.' && end < text.size() && IsDigit(text[end]))) {
            while (end < text.size() && (IsDigit(text[end]) || text[end] == '.')) {
                ++end;
            }
            // "1e3" and "1e-3", but not the unit in "1 in"
            if (end < text.size() && (text[end] == 'e' || text[end] == 'E')) {
                std::size_t digits = end + 1;
                if (digits < text.size() && (text[digits] == '+' || text[digits] == '-')) {
                    ++digits;
                }
                if (digits < text.size() && IsDigit(text[digits])) {
                    end = digits;
                    while (end < text.size() && IsDigit(text[end])) {
                        ++end;
                    }
                }
            }
            out.push_back({Token::Kind::Number, std::string(text.substr(i, end - i))});
            i = end;
            continue;
        }
        // A unit only follows a number or a closing parenthesis. Anywhere else, "in" is a parameter.
        if (!out.empty() && (out.back().kind == Token::Kind::Number || out.back().text == ")")) {
            const auto found = [&]() -> const Symbol* {
                for (const auto& symbol : kSymbols) {
                    const std::size_t after = i + symbol.text.size();
                    if (text.substr(i, symbol.text.size()) == symbol.text &&
                        (symbol.text == "\"" || after == text.size() || !IsNamePart(text[after]))) {
                        return &symbol;
                    }
                }
                return nullptr;
            }();
            if (found) {
                out.push_back({Token::Kind::Unit, std::string(found->text), found->factor});
                i += found->text.size();
                continue;
            }
        }
        if (IsNameStart(c)) {
            while (end < text.size() && IsNamePart(text[end])) {
                ++end;
            }
            std::string name(text.substr(i, end - i));
            std::size_t next = end;
            while (next < text.size() && text[next] == ' ') {
                ++next;
            }
            const bool isFunction = (next < text.size() && text[next] == '(') || name == "pi";
            out.push_back({isFunction ? Token::Kind::Function : Token::Kind::Name, std::move(name)});
            i = end;
            continue;
        }
        out.push_back({Token::Kind::Other, std::string(1, c)});
        i = end;
    }
    return out;
}

/// "1 1/2" as (1+1/2)
void JoinMixedNumbers(std::vector<Token>& tokens) {
    using Kind = Token::Kind;
    for (std::size_t i = 0; i + 3 < tokens.size(); ++i) {
        if (tokens[i].kind == Kind::Number && tokens[i + 1].kind == Kind::Number && tokens[i + 2].text == "/" &&
            tokens[i + 3].kind == Kind::Number) {
            tokens[i].text = "(" + tokens[i].text + "+" + tokens[i + 1].text + "/" + tokens[i + 3].text + ")";
            tokens.erase(tokens.begin() + static_cast<std::ptrdiff_t>(i) + 1, tokens.begin() + static_cast<std::ptrdiff_t>(i) + 4);
        }
    }
}

std::string Joined(const std::vector<Token>& tokens, std::size_t count) {
    std::string out;
    for (std::size_t i = 0; i < count; ++i) {
        const bool spaced = !out.empty() && tokens[i].text.size() == 1 && std::string_view("+-*/").find(tokens[i].text.front()) != std::string_view::npos;
        out += spaced ? " " + tokens[i].text + " " : tokens[i].text;
    }
    return out;
}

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
