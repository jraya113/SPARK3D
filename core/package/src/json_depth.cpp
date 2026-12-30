#include "spark3d/package/package.hpp"

#include <algorithm>
#include <array>
#include <span>

namespace spark3d::package {

namespace {

constexpr int kDeepest = 1000; // Lists inside each other in a JSON text

/// How far a reader of JSON is: in how many lists, and in which part of a text.
struct Level {
    int depth = 0;
    bool isText = false;
    bool isEscaped = false; // After a backslash
    int digits = 0;         // Still to come of a character written as \u005b
    unsigned code = 0;
};

/// Takes the next character of a text that is JSON. The characters of the texts in it go on to the next
/// level. False when there are too many lists inside each other.
bool Take(std::span<Level> levels, char c) {
    if (levels.empty()) {
        return true;
    }
    Level& me = levels.front();
    const auto inside = levels.subspan(1);
    if (!me.isText) {
        if (c == '"') {
            me.isText = true;
            std::ranges::fill(inside, Level{});
        } else if (c == '[' || c == '{') {
            return ++me.depth <= kDeepest;
        } else if (c == ']' || c == '}') {
            me.depth = std::max(0, me.depth - 1);
        }
        return true;
    }
    if (me.digits > 0) {
        const int digit = c >= '0' && c <= '9' ? c - '0' : (c | 0x20) >= 'a' && (c | 0x20) <= 'f' ? (c | 0x20) - 'a' + 10 : 0;
        me.code = me.code * 16U + static_cast<unsigned>(digit);
        if (--me.digits > 0) {
            return true;
        }
        c = me.code < 0x80U ? static_cast<char>(me.code) : ' ';
    } else if (me.isEscaped) {
        me.isEscaped = false;
        if (c == 'u') {
            me.digits = 4;
            me.code = 0;
            return true;
        }
        if (c != '"' && c != '\\') {
            c = ' '; // A new line or the like
        }
    } else if (c == '\\') {
        me.isEscaped = true;
        return true;
    } else if (c == '"') {
        me.isText = false;
        return true;
    }
    return Take(inside, c);
}

} // namespace

bool IsTooDeep(std::string_view json) {
    std::array<Level, 4> levels; // Texts that are JSON hold texts that are JSON.
    return !std::ranges::all_of(json, [&](char c) { return Take(levels, c); });
}

} // namespace spark3d::package
