#include "spark3d/package/xml_reader.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <locale>
#include <sstream>
#include <utility>

namespace spark3d::package {

namespace {

/// The letter of a number in Unicode as UTF-8, or nothing when there is no such letter.
std::string Letter(unsigned long code) {
    const auto byte = [](unsigned long value) { return static_cast<char>(static_cast<unsigned char>(value)); };
    if (code == 0 || code > 0x10FFFF || (code >= 0xD800 && code <= 0xDFFF)) {
        return {};
    }
    if (code < 0x80) {
        return {byte(code)};
    }
    if (code < 0x800) {
        return {byte(0xC0 | (code >> 6)), byte(0x80 | (code & 0x3F))};
    }
    if (code < 0x10000) {
        return {byte(0xE0 | (code >> 12)), byte(0x80 | ((code >> 6) & 0x3F)), byte(0x80 | (code & 0x3F))};
    }
    return {byte(0xF0 | (code >> 18)), byte(0x80 | ((code >> 12) & 0x3F)), byte(0x80 | ((code >> 6) & 0x3F)),
            byte(0x80 | (code & 0x3F))};
}

/// Takes one entity such as `&amp;` or `&#176;` from the front of the text.
std::string TakeEntity(std::string_view& text) {
    constexpr std::pair<std::string_view, std::string_view> kNamed[] = {
        {"&lt;", "<"}, {"&gt;", ">"}, {"&quot;", "\""}, {"&apos;", "'"}, {"&amp;", "&"}};
    for (const auto& [entity, letter] : kNamed) {
        if (text.starts_with(entity)) {
            text.remove_prefix(entity.size());
            return std::string(letter);
        }
    }
    if (const auto end = text.find(';'); text.starts_with("&#") && end != std::string_view::npos && end < 12) {
        std::string_view number = text.substr(2, end - 2);
        const bool hex = number.starts_with('x');
        number.remove_prefix(hex ? 1 : 0);
        unsigned long code = 0;
        const auto [rest, error] = std::from_chars(number.data(), number.data() + number.size(), code, hex ? 16 : 10);
        if (error == std::errc() && rest == number.data() + number.size()) {
            if (auto letter = Letter(code); !letter.empty()) {
                text.remove_prefix(end + 1);
                return letter;
            }
        }
    }
    text.remove_prefix(1);
    return "&";
}

} // namespace

std::optional<double> ToNumber(std::string_view text) {
    std::istringstream in{std::string(text)};
    in.imbue(std::locale::classic());
    double value = 0.0;
    if (!(in >> value) || !std::isfinite(value)) {
        return std::nullopt;
    }
    in >> std::ws;
    return in.eof() ? std::optional(value) : std::nullopt;
}

std::string Unescape(std::string_view text) {
    std::string out;
    while (!text.empty()) {
        if (text.front() == '&') {
            out += TakeEntity(text);
        } else {
            out += text.front();
            text.remove_prefix(1);
        }
    }
    return out;
}

std::optional<Tag> NextTag(std::string_view text, std::size_t& at) {
    constexpr std::string_view kSpace = " \t\r\n";
    while (true) {
        at = text.find('<', at);
        if (at == std::string_view::npos) {
            return std::nullopt;
        }
        if (text.substr(at).starts_with("<!--")) {
            const std::size_t end = text.find("-->", at);
            if (end == std::string_view::npos) {
                return std::nullopt;
            }
            at = end + 3;
            continue;
        }
        ++at;
        if (at < text.size() && (text[at] == '?' || text[at] == '!')) {
            continue;
        }
        break;
    }
    Tag tag;
    if (at < text.size() && text[at] == '/') {
        tag.closing = true;
        ++at;
    }
    const std::size_t nameEnd = std::min(text.find_first_of(" \t\r\n/>", at), text.size());
    tag.name = text.substr(at, nameEnd - at);
    at = nameEnd;
    while (true) {
        at = text.find_first_not_of(kSpace, at);
        if (at == std::string_view::npos) {
            return std::nullopt;
        }
        if (text[at] == '>') {
            ++at;
            return tag;
        }
        if (text[at] == '/') {
            ++at;
            continue;
        }
        const std::size_t equals = text.find('=', at);
        if (equals == std::string_view::npos) {
            return std::nullopt;
        }
        const std::size_t open = text.find_first_of("\"'", equals);
        const std::size_t close = open == std::string_view::npos ? open : text.find(text[open], open + 1);
        if (close == std::string_view::npos) {
            return std::nullopt;
        }
        std::string_view key = text.substr(at, equals - at);
        key = key.substr(0, key.find_first_of(kSpace));
        tag.attributes[std::string(key)] = Unescape(text.substr(open + 1, close - open - 1));
        at = close + 1;
    }
}

} // namespace spark3d::package
