#include "length_tokens.hpp"

#include <array>
#include <cctype>

namespace spark3d::document::length {

namespace {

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

} // namespace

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

} // namespace spark3d::document::length
