#include "plc_compiler_parts.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

// Divides the text of a program into words, numbers, times and signs.
namespace spark3d::plc::compiling {

namespace {

bool IsLetter(char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_'; }
bool IsDigit(char c) { return c >= '0' && c <= '9'; }
char Upper(char c) { return c >= 'a' && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c; }

/// Takes a number such as "12.5" from the start of a text.
std::optional<double> TakeNumber(std::string_view& text) {
    const auto end = std::min(text.find_first_not_of("0123456789."), text.size());
    const auto out = io::detail::ParseDouble(text.substr(0, end));
    text.remove_prefix(end);
    return out;
}

} // namespace

void Lexer::Run() {
    while (Skip()) {
        const char c = text_[at_];
        if (IsLetter(c)) {
            Word();
        } else if (IsDigit(c)) {
            Number();
        } else if (c == '\'' || c == '"') {
            String(c);
        } else if (c == '%') {
            ++at_;
            Add(Token::Sort::Address, Take([](char x) { return IsLetter(x) || IsDigit(x) || x == '.' || x == '*'; }));
        } else {
            Sign();
        }
    }
}

std::string Lexer::Take(const auto& isPart) {
    std::string out;
    while (at_ < text_.size() && isPart(text_[at_])) {
        out += Upper(text_[at_++]);
    }
    return out;
}

bool Lexer::Skip() {
    while (at_ < text_.size()) {
        const char c = Peek();
        const char d = Peek(1);
        if (c == '\n') {
            ++line_;
            ++at_;
        } else if (c == ' ' || c == '\t' || c == '\r' || c == '\f') {
            ++at_;
        } else if (c == '/' && d == '/') {
            at_ = std::min(text_.find('\n', at_), text_.size());
        } else if (c == '(' && d == '*') {
            Comment("(*", "*)");
        } else if (c == '/' && d == '*') {
            Comment("/*", "*/");
        } else if (c == '{') {
            Comment("{", "}");
        } else {
            return true;
        }
    }
    return false;
}

void Lexer::Comment(std::string_view open, std::string_view close) {
    const int start = line_;
    int depth = 0;
    do {
        const auto rest = text_.substr(at_);
        if (rest.empty()) {
            Fail(start, "A comment has no end");
        }
        if (rest.starts_with(open)) {
            ++depth;
            at_ += open.size();
        } else if (rest.starts_with(close)) {
            --depth;
            at_ += close.size();
        } else {
            line_ += rest[0] == '\n' ? 1 : 0;
            ++at_;
        }
    } while (depth > 0);
}

void Lexer::Word() {
    std::string word = Take([](char c) { return IsLetter(c) || IsDigit(c); });
    if (Peek() != '#') {
        Add(Token::Sort::Name, std::move(word));
        return;
    }
    // Such as T#1s, INT#5, 'text' of a type or Color#Red
    ++at_;
    static const std::set<std::string> clocks{"T", "TIME", "LT", "LTIME", "D", "DATE", "LD", "LDATE", "TOD", "TIME_OF_DAY", "LTOD", "DT", "DATE_AND_TIME", "LDT"};
    if (clocks.contains(word)) {
        Add(Token::Sort::Literal, word + "#" + Take([](char c) { return IsLetter(c) || IsDigit(c) || c == '.' || c == '-' || c == '+' || c == ':'; }));
        return;
    }
    Add(Token::Sort::Name, std::move(word));
    Add(Token::Sort::Sign, "#");
}

void Lexer::Number() {
    std::string out = Take([](char c) { return IsDigit(c) || c == '_'; });
    if (Peek() == '#') {
        ++at_;
        out += "#" + Take([](char c) { return IsDigit(c) || IsLetter(c); });
    } else {
        if (Peek() == '.' && IsDigit(Peek(1))) {
            ++at_;
            out += "." + Take([](char c) { return IsDigit(c) || c == '_'; });
        }
        const bool isSigned = Peek(1) == '-' || Peek(1) == '+';
        if ((Peek() == 'e' || Peek() == 'E') && IsDigit(Peek(isSigned ? 2 : 1))) {
            ++at_;
            out += 'E';
            if (isSigned) {
                out += text_[at_++];
            }
            out += Take(IsDigit);
        }
    }
    std::erase(out, '_');
    Add(Token::Sort::Number, std::move(out));
}

void Lexer::String(char quote) {
    std::string out;
    for (++at_; Peek() != quote || Peek(1) == quote; ++at_) {
        if (at_ >= text_.size() || Peek() == '\n') {
            Fail(line_, "A text has no end");
        }
        if (Peek() == quote) { // Two of them stand for one in the text.
            out += text_[++at_];
            continue;
        }
        if (Peek() != '$') {
            out += text_[at_];
            continue;
        }
        const char c = Upper(Peek(1));
        unsigned code = 0;
        const auto [end, error] = std::from_chars(text_.data() + at_ + 1, text_.data() + std::min(at_ + 3, text_.size()), code, 16);
        if (error == std::errc() && end == text_.data() + at_ + 3) {
            out += static_cast<char>(code);
            at_ += 2;
            continue;
        }
        out += c == 'N' || c == 'L' ? '\n' : c == 'R' ? '\r'
                                         : c == 'T'   ? '\t'
                                         : c == 'P'   ? '\f'
                                                      : Peek(1);
        ++at_;
    }
    ++at_;
    Add(Token::Sort::Text, std::move(out));
}

void Lexer::Sign() {
    const auto rest = text_.substr(at_);
    for (const std::string_view sign : {":=", "=>", "<=", ">=", "<>", "**", ".."}) {
        if (rest.starts_with(sign)) {
            at_ += sign.size();
            Add(Token::Sort::Sign, std::string(sign));
            return;
        }
    }
    if (std::string_view("+-*/&=<>()[],;:.#^").find(rest[0]) == std::string_view::npos) {
        Fail(line_, std::string("The program has a sign that does not belong there: ") + rest[0]);
    }
    ++at_;
    Add(Token::Sort::Sign, std::string(1, rest[0]));
}

std::optional<std::int64_t> ReadDuration(std::string text) {
    std::erase(text, '_');
    const bool isNegative = text.starts_with('-');
    std::string_view rest = text;
    rest.remove_prefix(isNegative ? 1 : 0);
    double sum = 0.0;
    if (rest.empty()) {
        return std::nullopt;
    }
    while (!rest.empty()) {
        const auto number = TakeNumber(rest);
        if (!number) {
            return std::nullopt;
        }
        static constexpr auto kUnits = std::to_array<std::pair<std::string_view, double>>(
            {{"MS", 1e6}, {"US", 1e3}, {"NS", 1.0}, {"D", 86400e9}, {"H", 3600e9}, {"M", 60e9}, {"S", 1e9}});
        const auto unit = std::ranges::find_if(kUnits, [&rest](const auto& u) { return rest.starts_with(u.first); });
        if (unit == kUnits.end()) {
            return std::nullopt;
        }
        sum += *number * unit->second;
        rest.remove_prefix(unit->first.size());
    }
    return static_cast<std::int64_t>(std::llround(isNegative ? -sum : sum));
}

std::optional<std::int64_t> ReadClock(std::string_view text, bool hasDate, bool hasTime) {
    const auto number = [&text](char after) -> std::optional<double> {
        const auto out = TakeNumber(text);
        if (!out) {
            return std::nullopt;
        }
        if (after != '\0' && !text.empty()) {
            if (text.front() != after) {
                return std::nullopt;
            }
            text.remove_prefix(1);
        }
        return out;
    };
    double seconds = 0.0;
    if (hasDate) {
        const auto year = number('-');
        const auto month = number('-');
        const auto day = number(hasTime ? '-' : '\0');
        if (!year || !month || !day) {
            return std::nullopt;
        }
        const std::chrono::year_month_day date{std::chrono::year(static_cast<int>(*year)), std::chrono::month(static_cast<unsigned>(std::max(0.0, *month))),
                                               std::chrono::day(static_cast<unsigned>(std::max(0.0, *day)))};
        if (!date.ok()) {
            return std::nullopt;
        }
        seconds = static_cast<double>(std::chrono::sys_days(date).time_since_epoch().count()) * 86400.0;
    }
    std::int64_t out = static_cast<std::int64_t>(seconds) * 1'000'000'000;
    if (hasTime) {
        const auto hours = number(':');
        const auto minutes = number(':');
        const auto rest = text.empty() ? std::optional(0.0) : number('\0');
        if (!hours || !minutes || !rest) {
            return std::nullopt;
        }
        out += static_cast<std::int64_t>(std::llround((*hours * 3600.0 + *minutes * 60.0 + *rest) * 1e9));
    }
    return text.empty() ? std::optional(out) : std::nullopt;
}

} // namespace spark3d::plc::compiling
