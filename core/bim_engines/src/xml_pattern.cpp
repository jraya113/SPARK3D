#include "xml_pattern.hpp"

#include <algorithm>
#include <cstddef>
#include <memory>
#include <string>

namespace spark3d::bim_engines {

namespace {

constexpr char32_t kLast = 0x10FFFF;
constexpr std::size_t kMostStates = 2000;
constexpr int kMostSteps = 20'000; // Of making the states, because empty groups make none
constexpr int kMostRepeats = 2000;
constexpr int kDeepest = 100;
constexpr std::size_t kLongestText = 10'000;

/// UTF-8. A byte that is none stands for itself.
std::vector<char32_t> LettersOf(std::string_view text) {
    std::vector<char32_t> letters;
    for (std::size_t i = 0; i < text.size();) {
        const auto first = static_cast<unsigned char>(text[i]);
        const std::size_t length = first >= 0xF0 ? 4 : first >= 0xE0 ? 3 : first >= 0xC0 ? 2 : 1;
        char32_t letter = length == 1 ? first : first & (0x7FU >> length);
        bool isWhole = i + length <= text.size();
        for (std::size_t k = 1; k < length && isWhole; ++k) {
            const auto more = static_cast<unsigned char>(text[i + k]);
            isWhole = (more & 0xC0U) == 0x80U;
            letter = (letter << 6U) | (more & 0x3FU);
        }
        letters.push_back(isWhole ? letter : first);
        i += isWhole ? length : 1;
    }
    return letters;
}

LetterRanges InOrder(LetterRanges ranges) {
    std::sort(ranges.begin(), ranges.end());
    LetterRanges out;
    for (const auto& range : ranges) {
        if (!out.empty() && range.first <= out.back().second + 1) {
            out.back().second = std::max(out.back().second, range.second);
        } else {
            out.push_back(range);
        }
    }
    return out;
}

LetterRanges AllBut(const LetterRanges& ranges) {
    LetterRanges out;
    char32_t from = 0;
    for (const auto& [first, last] : InOrder(ranges)) {
        if (first > from) {
            out.emplace_back(from, first - 1);
        }
        from = last + 1;
    }
    if (from <= kLast) {
        out.emplace_back(from, kLast);
    }
    return out;
}

LetterRanges Without(const LetterRanges& ranges, const LetterRanges& less) {
    auto rest = AllBut(ranges);
    rest.insert(rest.end(), less.begin(), less.end());
    return AllBut(rest);
}

bool Has(const LetterRanges& ranges, char32_t letter) {
    const auto after = std::upper_bound(ranges.begin(), ranges.end(), letter, [](char32_t value, const auto& range) { return value < range.first; });
    return after != ranges.begin() && std::prev(after)->second >= letter;
}

const LetterRanges kSpaces{{0x9, 0xA}, {0xD, 0xD}, {0x20, 0x20}};
const LetterRanges kDigits{{'0', '9'}};
/// What an XML name can begin with
const LetterRanges kNameStarts{{':', ':'}, {'A', 'Z'}, {'_', '_'}, {'a', 'z'}, {0xC0, 0xD6}, {0xD8, 0xF6}, {0xF8, 0x2FF}, {0x370, 0x37D}, {0x37F, 0x1FFF},
                              {0x200C, 0x200D}, {0x2070, 0x218F}, {0x2C00, 0x2FEF}, {0x3001, 0xD7FF}, {0xF900, 0xFDCF}, {0xFDF0, 0xFFFD}, {0x10000, 0xEFFFF}};
/// Punctuation, spaces and control characters, which \w leaves out. Beyond Latin letters only the common ones.
const LetterRanges kNoWords{{0x0, 0x23}, {0x25, 0x2A}, {0x2C, 0x2F}, {0x3A, 0x3B}, {0x3F, 0x40}, {0x5B, 0x5D}, {0x5F, 0x5F}, {0x7B, 0x7B}, {0x7D, 0x7D},
                           {0x7F, 0xA1}, {0xA7, 0xA7}, {0xAB, 0xAB}, {0xAD, 0xAD}, {0xB6, 0xB7}, {0xBB, 0xBB}, {0xBF, 0xBF}, {0x2000, 0x2043}, {0x2045, 0x2051},
                           {0x2053, 0x206F}, {0x3000, 0x3003}};

LetterRanges NameLetters() {
    auto all = kNameStarts;
    all.insert(all.end(), {{'-', '.'}, {'0', '9'}, {0xB7, 0xB7}, {0x300, 0x36F}, {0x203F, 0x2040}});
    return InOrder(std::move(all));
}

/// A part of a pattern: a letter, one after another, one of several, or a repeated one
struct Part {
    enum class Kind { Letter, Row, Choice, Repeat } kind = Kind::Row;
    LetterRanges letters{};
    std::vector<Part> parts{};
    int least = 0; // Of Repeat
    int most = 0;  // -1 for any number
};

} // namespace

/// Reads the text and turns it into states. Anything odd ends it.
class PatternReader {
public:
    explicit PatternReader(std::string_view text) : text_(LettersOf(text)) {}

    std::optional<XmlPattern> Run() {
        const Part all = Choice(0);
        if (isOdd_ || at_ != text_.size()) {
            return std::nullopt;
        }
        XmlPattern pattern;
        states_ = &pattern.states_;
        const int end = Add({XmlPattern::State::Kind::End});
        pattern.start_ = Build(all, end);
        return isOdd_ ? std::nullopt : std::optional(std::move(pattern));
    }

private:
    [[nodiscard]] bool Sees(char32_t letter) const { return at_ < text_.size() && text_[at_] == letter; }
    bool Take(char32_t letter) {
        const bool isNext = Sees(letter);
        at_ += isNext ? 1 : 0;
        return isNext;
    }
    char32_t Next() {
        if (at_ < text_.size()) {
            return text_[at_++];
        }
        isOdd_ = true;
        return 0;
    }

    Part Choice(int depth) {
        Part choice{Part::Kind::Choice};
        if (depth > kDeepest) {
            isOdd_ = true;
            return choice;
        }
        do {
            Part row;
            while (!isOdd_ && at_ < text_.size() && !Sees('|') && !Sees(')')) {
                row.parts.push_back(Piece(depth));
            }
            choice.parts.push_back(std::move(row));
        } while (!isOdd_ && Take('|'));
        return choice;
    }

    Part Piece(int depth) {
        Part atom = Atom(depth);
        int least = 1;
        int most = 1;
        if (Take('?')) {
            least = 0;
        } else if (Take('*')) {
            least = 0;
            most = -1;
        } else if (Take('+')) {
            most = -1;
        } else if (Take('{')) {
            least = most = Count();
            if (Take(',')) {
                most = Sees('}') ? -1 : Count();
            }
            isOdd_ = isOdd_ || !Take('}') || (most >= 0 && most < least);
        } else {
            return atom;
        }
        Part repeat{Part::Kind::Repeat};
        repeat.least = least;
        repeat.most = most;
        repeat.parts.push_back(std::move(atom));
        return repeat;
    }

    int Count() {
        int count = -1;
        while (at_ < text_.size() && Has(kDigits, text_[at_]) && count <= kMostRepeats) {
            count = std::max(count, 0) * 10 + static_cast<int>(text_[at_++] - U'0');
        }
        isOdd_ = isOdd_ || count < 0 || count > kMostRepeats;
        return isOdd_ ? 0 : count;
    }

    Part Atom(int depth) {
        if (Take('(')) {
            Part inner = Choice(depth + 1);
            isOdd_ = isOdd_ || !Take(')');
            return inner;
        }
        Part letter{Part::Kind::Letter};
        if (Take('[')) {
            letter.letters = Letters(depth);
        } else if (Take('\\')) {
            letter.letters = Escaped().first;
        } else if (Take('.')) {
            letter.letters = AllBut({{0xA, 0xA}, {0xD, 0xD}});
        } else {
            const char32_t next = Next();
            isOdd_ = isOdd_ || std::u32string_view(U"?*+{}]").find(next) != std::u32string_view::npos;
            letter.letters = {{next, next}};
        }
        return letter;
    }

    /// The letters after a backslash, and whether it is a single one
    std::pair<LetterRanges, bool> Escaped() {
        const char32_t next = Next();
        switch (next) {
        case 'n': return {{{0xA, 0xA}}, true};
        case 'r': return {{{0xD, 0xD}}, true};
        case 't': return {{{0x9, 0x9}}, true};
        case 's': return {kSpaces, false};
        case 'S': return {AllBut(kSpaces), false};
        case 'd': return {kDigits, false};
        case 'D': return {AllBut(kDigits), false};
        case 'i': return {kNameStarts, false};
        case 'I': return {AllBut(kNameStarts), false};
        case 'c': return {NameLetters(), false};
        case 'C': return {AllBut(NameLetters()), false};
        case 'w': return {AllBut(kNoWords), false};
        case 'W': return {kNoWords, false};
        default: break;
        }
        isOdd_ = isOdd_ || std::u32string_view(U"\\|.-^?*+{}()[]").find(next) == std::u32string_view::npos;
        return {{{next, next}}, true};
    }

    /// What stands in square brackets, after the first one
    LetterRanges Letters(int depth) {
        if (depth > kDeepest) {
            isOdd_ = true;
            return {};
        }
        const bool isNot = Take('^');
        LetterRanges ranges;
        LetterRanges less;
        bool isFirst = true;
        while (!isOdd_ && !Take(']')) {
            if (!isFirst && Sees('-') && at_ + 1 < text_.size() && text_[at_ + 1] == '[') {
                at_ += 2;
                less = Letters(depth + 1);
                isOdd_ = isOdd_ || !Take(']');
                break;
            }
            isFirst = false;
            AddRange(ranges);
        }
        isOdd_ = isOdd_ || isFirst;
        const auto all = isNot ? AllBut(ranges) : InOrder(std::move(ranges));
        return less.empty() ? all : Without(all, less);
    }

    void AddRange(LetterRanges& ranges) {
        const auto [first, isOne] = OneOfClass();
        const bool isRange = isOne && Sees('-') && at_ + 1 < text_.size() && text_[at_ + 1] != ']' && text_[at_ + 1] != '[';
        if (!isRange) {
            ranges.insert(ranges.end(), first.begin(), first.end());
            return;
        }
        ++at_;
        const auto [last, isOneToo] = OneOfClass();
        if (!isOneToo || isOdd_ || last.front().first < first.front().first) {
            isOdd_ = true;
            return;
        }
        ranges.emplace_back(first.front().first, last.front().first);
    }

    std::pair<LetterRanges, bool> OneOfClass() {
        if (Take('\\')) {
            return Escaped();
        }
        const char32_t next = Next();
        isOdd_ = isOdd_ || next == '[';
        return {{{next, next}}, true};
    }

    int Add(XmlPattern::State state) {
        if (states_->size() >= kMostStates) {
            isOdd_ = true;
            return 0;
        }
        states_->push_back(std::move(state));
        return static_cast<int>(states_->size()) - 1;
    }

    int Either(int one, int other) { return Add({XmlPattern::State::Kind::Either, one, other}); }

    /// The state where the part begins, when `next` comes after it
    int Build(const Part& part, int next) {
        if (isOdd_ || ++steps_ > kMostSteps) {
            isOdd_ = true;
            return next;
        }
        switch (part.kind) {
        case Part::Kind::Letter:
            return Add({XmlPattern::State::Kind::Letter, next, -1, part.letters});
        case Part::Kind::Row:
            for (auto each = part.parts.rbegin(); each != part.parts.rend(); ++each) {
                next = Build(*each, next);
            }
            return next;
        case Part::Kind::Choice: {
            int start = Build(part.parts.back(), next);
            for (std::size_t i = part.parts.size() - 1; i-- > 0;) {
                start = Either(Build(part.parts[i], next), start);
            }
            return start;
        }
        default:
            return BuildRepeat(part, next);
        }
    }

    int BuildRepeat(const Part& part, int next) {
        const Part& inner = part.parts.front();
        int start = next;
        if (part.most < 0) {
            const int again = Either(-1, next);
            const int begin = Build(inner, again);
            (*states_)[static_cast<std::size_t>(again)].next = begin;
            start = again;
        }
        for (int i = part.least; i < part.most && !isOdd_; ++i) {
            start = Either(Build(inner, start), next);
        }
        for (int i = 0; i < part.least && !isOdd_; ++i) {
            start = Build(inner, start);
        }
        return start;
    }

    std::vector<char32_t> text_;
    std::size_t at_ = 0;
    bool isOdd_ = false;
    int steps_ = 0;
    std::vector<XmlPattern::State>* states_ = nullptr;
};

std::optional<XmlPattern> XmlPattern::Read(std::string_view text) {
    return PatternReader(text).Run();
}

bool XmlPattern::Fits(std::string_view text) const {
    const auto letters = LettersOf(text);
    if (letters.size() > kLongestText) {
        return false;
    }
    std::vector<std::size_t> seen(states_.size(), 0); // In which round, counted from 1
    std::vector<int> now;
    std::vector<int> next;
    std::vector<int> open;
    const auto enter = [&](std::vector<int>& into, int state, std::size_t round) {
        open.push_back(state);
        while (!open.empty()) {
            const int at = open.back();
            open.pop_back();
            const auto index = static_cast<std::size_t>(at);
            if (seen[index] == round) {
                continue;
            }
            seen[index] = round;
            if (states_[index].kind == State::Kind::Either) {
                open.push_back(states_[index].next);
                open.push_back(states_[index].other);
            } else {
                into.push_back(at);
            }
        }
    };
    enter(now, start_, 1);
    for (std::size_t i = 0; i < letters.size() && !now.empty(); ++i) {
        next.clear();
        for (const int at : now) {
            const auto& state = states_[static_cast<std::size_t>(at)];
            if (state.kind == State::Kind::Letter && Has(state.letters, letters[i])) {
                enter(next, state.next, i + 2);
            }
        }
        std::swap(now, next);
    }
    return std::any_of(now.begin(), now.end(), [&](int at) { return states_[static_cast<std::size_t>(at)].kind == State::Kind::End; });
}

} // namespace spark3d::bim_engines
