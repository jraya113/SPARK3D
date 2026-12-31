#include "dxf_words.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <system_error>

namespace spark3d::io::detail {

namespace {

constexpr std::uint32_t kUnknown = 0xfffdU;

void Append(std::string& out, std::uint32_t sign) {
    if (sign > 0x10ffffU || (sign >= 0xd800U && sign < 0xe000U)) {
        sign = kUnknown;
    }
    const auto put = [&out](std::uint32_t byte) { out.push_back(static_cast<char>(static_cast<unsigned char>(byte))); };
    if (sign < 0x80U) {
        put(sign);
    } else if (sign < 0x800U) {
        put(0xc0U | (sign >> 6U));
        put(0x80U | (sign & 0x3fU));
    } else if (sign < 0x10000U) {
        put(0xe0U | (sign >> 12U));
        put(0x80U | ((sign >> 6U) & 0x3fU));
        put(0x80U | (sign & 0x3fU));
    } else {
        put(0xf0U | (sign >> 18U));
        put(0x80U | ((sign >> 12U) & 0x3fU));
        put(0x80U | ((sign >> 6U) & 0x3fU));
        put(0x80U | (sign & 0x3fU));
    }
}

/// How many bytes the UTF-8 letter at the start has. 0 when there is none
std::size_t LetterAt(std::string_view text) {
    const auto byte = [&text](std::size_t i) { return static_cast<unsigned char>(text[i]); };
    const std::size_t size = byte(0) < 0x80U ? 1 : byte(0) >= 0xc2U && byte(0) < 0xe0U ? 2 : (byte(0) & 0xf0U) == 0xe0U ? 3 : byte(0) >= 0xf0U && byte(0) < 0xf5U ? 4 : 0;
    if (size == 0 || size > text.size()) {
        return 0;
    }
    for (std::size_t i = 1; i < size; ++i) {
        if ((byte(i) & 0xc0U) != 0x80U) {
            return 0;
        }
    }
    const bool isWrong = (byte(0) == 0xe0U && byte(1) < 0xa0U) || (byte(0) == 0xedU && byte(1) >= 0xa0U) ||
                         (byte(0) == 0xf0U && byte(1) < 0x90U) || (byte(0) == 0xf4U && byte(1) >= 0x90U);
    return isWrong ? 0 : size;
}

/// Files from before 2007 are not UTF-8. Nearly all of them have the letters of western Windows.
std::string InUtf8(std::string_view text) {
    static constexpr std::array<std::uint16_t, 32> kWindows{
        0x20ac, 0xfffd, 0x201a, 0x0192, 0x201e, 0x2026, 0x2020, 0x2021, 0x02c6, 0x2030, 0x0160, 0x2039, 0x0152, 0xfffd, 0x017d, 0xfffd,
        0xfffd, 0x2018, 0x2019, 0x201c, 0x201d, 0x2022, 0x2013, 0x2014, 0x02dc, 0x2122, 0x0161, 0x203a, 0x0153, 0xfffd, 0x017e, 0x0178};
    bool isUtf8 = true;
    for (std::size_t i = 0; i < text.size() && isUtf8;) {
        const std::size_t size = LetterAt(text.substr(i));
        isUtf8 = size > 0;
        i += size;
    }
    if (isUtf8) {
        return std::string(text);
    }
    std::string out;
    for (const char c : text) {
        const std::uint32_t byte = static_cast<unsigned char>(c);
        Append(out, byte >= 0x80U && byte < 0xa0U ? kWindows.at(byte - 0x80U) : byte);
    }
    return out;
}

/// "\U+2300" at the start of `rest`. Takes it off
bool TakeSign(std::string_view& rest, std::string& out) {
    constexpr std::size_t kLength = 7;
    if (rest.size() < kLength || !(rest.starts_with("\\U+") || rest.starts_with("\\u+"))) {
        return false;
    }
    std::uint32_t sign = 0;
    const char* const end = rest.data() + kLength;
    const auto read = std::from_chars(rest.data() + 3, end, sign, 16);
    if (read.ec != std::errc{} || read.ptr != end) {
        return false;
    }
    Append(out, sign);
    rest.remove_prefix(kLength);
    return true;
}

/// "%%c" at the start of `rest`. Takes it off
bool TakePercent(std::string_view& rest, std::string& out) {
    if (rest.size() < 3 || !rest.starts_with("%%")) {
        return false;
    }
    std::uint32_t number = 0;
    const char* const end = rest.data() + std::min<std::size_t>(rest.size(), 5);
    if (const auto read = std::from_chars(rest.data() + 2, end, number); read.ec == std::errc{} && read.ptr == rest.data() + 5) {
        if (number >= 0x20U) {
            Append(out, number);
        }
        rest.remove_prefix(5);
        return true;
    }
    switch (rest[2]) {
    case 'c':
    case 'C': out += "\u2300"; break;
    case 'd':
    case 'D': out += "\u00b0"; break;
    case 'p':
    case 'P': out += "\u00b1"; break;
    case '%': out += '%'; break;
    case 'u': // Underlined, a line above, struck out
    case 'U':
    case 'o':
    case 'O':
    case 'k':
    case 'K': break;
    default: return false;
    }
    rest.remove_prefix(3);
    return true;
}

/// "^I" stands for a tab, and "^ " for the sign itself.
bool TakeControl(std::string_view& rest, std::string& out) {
    if (rest.size() < 2 || rest[0] != '^') {
        return false;
    }
    if (rest[1] == 'I') {
        out += '\t';
    } else if (rest[1] == 'J') {
        out += '\n';
    } else if (rest[1] == ' ') {
        out += '^';
    } else if (rest[1] != 'M') {
        return false;
    }
    rest.remove_prefix(2);
    return true;
}

/// "+0.1^-0.2" of a tolerance, "1/2" or "1#2" of a fraction
void AppendStacked(std::string_view stacked, std::string& out) {
    for (std::size_t i = 0; i < stacked.size(); ++i) {
        const char c = stacked[i];
        if (c == '\\' && i + 1 < stacked.size()) {
            out += stacked[++i];
        } else if (c == '^') {
            if (!out.empty() && out.back() != ' ') {
                out += ' ';
            }
            i += i + 1 < stacked.size() && stacked[i + 1] == ' ' ? 1 : 0;
        } else {
            out += c == '#' ? '/' : c;
        }
    }
}

/// What follows a backslash in a long text. Takes it off
void TakeCommand(std::string_view& rest, std::string& out) {
    constexpr std::string_view kWithValue = "ACcFfHQTWp";
    const char command = rest.size() > 1 ? rest[1] : '\\';
    rest.remove_prefix(std::min<std::size_t>(rest.size(), 2));
    if (command == 'P' || command == 'N' || command == 'X') {
        out += '\n';
    } else if (command == '~') {
        out += ' ';
    } else if (command == '\\' || command == '{' || command == '}') {
        out += command;
    } else if (command == 'S' || kWithValue.find(command) != std::string_view::npos) {
        const std::size_t end = rest.find(';');
        const auto value = rest.substr(0, end);
        if (command == 'S') {
            // A fraction after a number, such as 1 1/2
            if (!out.empty() && value.find_first_of("/#") != std::string_view::npos && out.back() >= '0' && out.back() <= '9') {
                out += ' ';
            }
            AppendStacked(value, out);
        }
        rest.remove_prefix(end == std::string_view::npos ? rest.size() : end + 1);
    }
    // The others, such as "\L" for underlined, stand alone.
}

} // namespace

std::string WordsOfText(std::string_view raw) {
    const std::string text = InUtf8(raw);
    std::string out;
    for (std::string_view rest = text; !rest.empty();) {
        if (!TakeSign(rest, out) && !TakePercent(rest, out) && !TakeControl(rest, out)) {
            out += rest.front();
            rest.remove_prefix(1);
        }
    }
    return out;
}

std::string WordsOfLongText(std::string_view raw) {
    const std::string text = InUtf8(raw);
    std::string out;
    for (std::string_view rest = text; !rest.empty();) {
        if (TakeSign(rest, out) || TakePercent(rest, out) || TakeControl(rest, out)) {
            continue;
        }
        if (rest.front() == '\\') {
            TakeCommand(rest, out);
            continue;
        }
        if (rest.front() != '{' && rest.front() != '}') { // They hold together what is formatted alike.
            out += rest.front();
        }
        rest.remove_prefix(1);
    }
    return out;
}

} // namespace spark3d::io::detail
