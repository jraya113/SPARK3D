#include "program_words.hpp"

#include <cmath>
#include <optional>

namespace spark3d::machining {

namespace {

constexpr bool IsBlank(char c) {
    return c == ' ' || c == '\t' || c == '\r';
}

/// The line without its remarks and blanks
std::string Bare(std::string_view text, std::string& problem) {
    std::string out;
    bool inRemark = false;
    for (const char c : text) {
        if (inRemark) {
            inRemark = c != ')';
        } else if (c == '(') {
            inRemark = true;
        } else if (c == ';') {
            break;
        } else if (!IsBlank(c)) {
            out += c;
        }
    }
    if (inRemark) {
        problem = "A remark has no closing bracket.";
    }
    return out;
}

constexpr bool IsDigit(char c) {
    return c >= '0' && c <= '9';
}

/// The number at the start of the text, which is then cut off. G-code has no exponents.
/// Not from_chars, which has no decimal numbers on some systems.
std::optional<double> TakeNumber(std::string_view& text) {
    const bool isNegative = text.starts_with('-');
    text.remove_prefix(isNegative || text.starts_with('+') ? 1 : 0);
    double digits = 0.0;
    double scale = 1.0;
    int count = 0;
    bool afterPoint = false;
    while (!text.empty() && (IsDigit(text.front()) || (text.front() == '.' && !afterPoint))) {
        if (text.front() == '.') {
            afterPoint = true;
        } else if (++count > 15) {
            return std::nullopt; // More than a double can hold exactly
        } else {
            digits = digits * 10.0 + (text.front() - '0');
            scale *= afterPoint ? 10.0 : 1.0;
        }
        text.remove_prefix(1);
    }
    if (count == 0) {
        return std::nullopt;
    }
    return (isNegative ? -digits : digits) / scale;
}

void ReadWords(std::string_view text, Line& line) {
    while (!text.empty()) {
        char letter = text.front();
        letter = letter >= 'a' && letter <= 'z' ? static_cast<char>(letter - 'a' + 'A') : letter;
        if (letter < 'A' || letter > 'Z') {
            line.problem = "This line holds a sign that is not G-code.";
            return;
        }
        text.remove_prefix(1);
        const auto value = TakeNumber(text);
        if (!value) {
            line.problem = "There is no usable number after " + std::string(1, letter) + ".";
            return;
        }
        line.words.push_back({letter, *value});
    }
}

} // namespace

const Word* Line::Find(char letter) const noexcept {
    for (const auto& word : words) {
        if (word.letter == letter) {
            return &word;
        }
    }
    return nullptr;
}

std::vector<Line> SplitProgram(std::string_view text, int& lines) {
    std::vector<Line> out;
    lines = 0;
    while (!text.empty()) {
        const auto end = text.find('\n');
        Line line;
        line.number = ++lines;
        std::string bare = Bare(text.substr(0, end), line.problem);
        text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
        std::string_view rest = bare;
        if (rest == "%") {
            continue; // Marks the start and the end of a program
        }
        rest.remove_prefix(rest.starts_with('/') ? 1 : 0); // A line that the machine can skip. It is read, to be safe.
        if (line.problem.empty()) {
            ReadWords(rest, line);
        }
        if (!line.words.empty() || !line.problem.empty()) {
            out.push_back(std::move(line));
        }
    }
    return out;
}

} // namespace spark3d::machining
