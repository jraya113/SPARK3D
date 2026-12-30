#include "step_cycles.hpp"

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <istream>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <vector>

namespace spark3d::io {

namespace {

/// The number after the "#" at this place
std::optional<std::uint64_t> NumberAt(std::string_view text, std::size_t at) {
    if (at >= text.size()) {
        return std::nullopt;
    }
    std::uint64_t number = 0;
    const auto read = std::from_chars(text.data() + at + 1, text.data() + text.size(), number);
    return read.ec == std::errc() ? std::optional(number) : std::nullopt;
}

/// Leaves out texts such as 'Bolt #5' and comments. A "#" at the start of a line ends a text, because in a damaged file
/// a text can have lost its own end.
std::string WithoutTexts(std::istream& file) {
    std::string rest;
    char last = ' ';
    char end = 0; // Of the text or comment that is being left out
    for (char c = 0; file.get(c); last = c) {
        if (end == '\'' && last == '\n' && c == '#') {
            end = 0;
        }
        if (end == '\'' ? c == '\'' : end == '*' && last == '*' && c == '/') {
            end = 0;
            c = ' ';
        } else if (end == 0 && (c == '\'' || (last == '/' && c == '*'))) {
            end = c;
            c = ' ';
        } else if (end == 0) {
            rest += c;
        }
    }
    return rest;
}

} // namespace

bool HasEndlessEdges(const std::filesystem::path& step) {
    // In a good file, such as "#7 = ORIENTED_EDGE('',*,*,#8,.T.);", number 8 is an edge that is not oriented.
    constexpr std::string_view kKind = "ORIENTED_EDGE";
    std::unordered_map<std::uint64_t, std::uint64_t> standsFor;
    std::ifstream file(step, std::ios::binary);
    for (std::string line; std::getline(file, line, ';');) {
        const std::size_t kind = line.find(kKind);
        if (kind == std::string::npos) {
            continue;
        }
        const auto own = NumberAt(line, line.find('#'));
        const auto edge = NumberAt(line, line.rfind('#'));
        if (own && edge) {
            standsFor[*own] = *edge;
        }
    }
    for (const auto& [own, edge] : standsFor) {
        std::size_t steps = 0;
        for (auto next = standsFor.find(edge); next != standsFor.end(); next = standsFor.find(next->second)) {
            if (++steps > 1000) { // So many in a row are not in any good file either.
                return true;
            }
        }
    }
    return false;
}

bool HasRepeatedNumbers(const std::filesystem::path& step) {
    std::ifstream file(step, std::ios::binary);
    const std::string text = WithoutTexts(file);
    if (text.find("&SCOPE") != std::string::npos) {
        return false; // Files from before 2002 can use a number once in each scope.
    }
    std::vector<std::uint64_t> given;
    for (std::size_t at = text.find('#'); at != std::string::npos; at = text.find('#', at + 1)) {
        const auto number = NumberAt(text, at);
        const std::size_t after = text.find_first_not_of("0123456789", at + 1);
        const std::size_t next = after == std::string::npos ? after : text.find_first_not_of(" \t\r\n", after);
        if (number && next != std::string::npos && text[next] == '=') {
            given.push_back(*number);
        }
    }
    std::ranges::sort(given);
    return std::ranges::adjacent_find(given) != given.end();
}

} // namespace spark3d::io
