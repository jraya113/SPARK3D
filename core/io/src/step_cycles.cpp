#include "step_cycles.hpp"

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <fstream>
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

bool HasRepeatedAndMissingNumbers(const std::filesystem::path& step) {
    // Numbers inside texts count too, because a damaged file can have a text without an end.
    std::vector<std::uint64_t> given;
    std::vector<std::uint64_t> used;
    std::ifstream file(step, std::ios::binary);
    for (std::string line; std::getline(file, line, ';');) {
        for (std::size_t at = line.find('#'); at != std::string::npos; at = line.find('#', at + 1)) {
            const auto number = NumberAt(line, at);
            if (!number) {
                continue;
            }
            const std::size_t after = line.find_first_not_of("0123456789", at + 1);
            const std::size_t next = after == std::string::npos ? after : line.find_first_not_of(" \t\r\n", after);
            const bool isGiven = next != std::string::npos && line[next] == '=';
            (isGiven ? given : used).push_back(*number);
        }
    }
    std::ranges::sort(given);
    if (std::ranges::adjacent_find(given) == given.end()) {
        return false;
    }
    return std::ranges::any_of(used, [&](std::uint64_t number) { return !std::ranges::binary_search(given, number); });
}

} // namespace spark3d::io
