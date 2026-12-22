#include "spoken_words.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <map>

namespace spark3d::services::voice {

namespace {

constexpr double kInch = 25.4;

bool IsDigit(char c) {
    return std::isdigit(static_cast<unsigned char>(c)) != 0;
}

bool IsLetter(char c) {
    return std::isalpha(static_cast<unsigned char>(c)) != 0;
}

std::string Lower(const std::string& text) {
    std::string out;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const auto rest = std::string_view(text).substr(i);
        const auto symbol = [&](std::string_view s, std::string_view as) {
            if (!rest.starts_with(s)) {
                return false;
            }
            out += as;
            i += s.size() - 1;
            return true;
        };
        if (symbol("\xC3\x97", " by ") || symbol("\xC2\xB0", " degrees ") || symbol("\xE2\x80\x93", "-") || symbol("\xE2\x88\x92", "-") ||
            symbol("\xE2\x80\x9D", " inches ") || symbol("\xE2\x80\x99", "'") || symbol("\xC3\x98", " diameter ") ||
            symbol("\xC2\xBD", " 1/2") || symbol("\xC2\xBC", " 1/4") || symbol("\xC2\xBE", " 3/4")) {
            continue;
        }
        out += static_cast<char>(std::tolower(static_cast<unsigned char>(text[i])));
    }
    return out;
}

const std::map<std::string, double>& SmallNumbers() {
    static const std::map<std::string, double> kNumbers{
        {"zero", 0},     {"oh", 0},       {"one", 1},       {"two", 2},        {"three", 3},     {"four", 4},     {"five", 5},
        {"six", 6},      {"seven", 7},    {"eight", 8},     {"nine", 9},       {"ten", 10},      {"eleven", 11},  {"twelve", 12},
        {"thirteen", 13}, {"fourteen", 14}, {"fifteen", 15}, {"sixteen", 16},   {"seventeen", 17}, {"eighteen", 18}, {"nineteen", 19},
        {"twenty", 20},  {"thirty", 30},  {"forty", 40},    {"fourty", 40},    {"fifty", 50},    {"sixty", 60},   {"seventy", 70},
        {"eighty", 80},  {"ninety", 90}};
    return kNumbers;
}

struct UnitOf {
    Unit unit = Unit::None;
    double factor = 1.0;
};

UnitOf UnitNamed(const std::string& word) {
    static const std::map<std::string, UnitOf> kUnits{
        {"mm", {Unit::Length, 1.0}},          {"mil", {Unit::Length, 1.0}},        {"mils", {Unit::Length, 1.0}},
        {"millimeter", {Unit::Length, 1.0}},  {"millimeters", {Unit::Length, 1.0}}, {"millimetre", {Unit::Length, 1.0}},
        {"millimetres", {Unit::Length, 1.0}}, {"cm", {Unit::Length, 10.0}},        {"centimeter", {Unit::Length, 10.0}},
        {"centimeters", {Unit::Length, 10.0}}, {"centimetre", {Unit::Length, 10.0}}, {"centimetres", {Unit::Length, 10.0}},
        {"m", {Unit::Length, 1000.0}},        {"meter", {Unit::Length, 1000.0}},   {"meters", {Unit::Length, 1000.0}},
        {"metre", {Unit::Length, 1000.0}},    {"metres", {Unit::Length, 1000.0}},  {"inch", {Unit::Length, kInch}},
        {"inches", {Unit::Length, kInch}},    {"\"", {Unit::Length, kInch}},       {"foot", {Unit::Length, 12.0 * kInch}},
        {"feet", {Unit::Length, 12.0 * kInch}}, {"degree", {Unit::Angle, 1.0}},    {"degrees", {Unit::Angle, 1.0}}};
    const auto found = kUnits.find(word);
    return found == kUnits.end() ? UnitOf{} : found->second;
}

/// Words, numbers, "," and "." for the end of a sentence.
std::vector<Word> Tokens(const std::string& text) {
    std::vector<Word> out;
    const auto at = [&](std::size_t i) { return i < text.size() ? text[i] : ' '; };
    for (std::size_t i = 0; i < text.size();) {
        const char c = text[i];
        const bool sign = c == '-' && (i == 0 || (!IsLetter(at(i - 1)) && !IsDigit(at(i - 1))));
        const auto digits = i + (sign ? 1 : 0);
        if (IsDigit(at(digits)) || (at(digits) == '.' && IsDigit(at(digits + 1)))) {
            std::string number = sign ? "-" : "";
            i = digits;
            for (; IsDigit(at(i)) || (at(i) == '.' && IsDigit(at(i + 1))) ||
                   // "1,250", but not "10,5"
                   (at(i) == ',' && IsDigit(at(i + 1)) && IsDigit(at(i + 2)) && IsDigit(at(i + 3)) && !IsDigit(at(i + 4)));
                 ++i) {
                if (text[i] != ',') {
                    number += text[i];
                }
            }
            out.push_back({{}, std::strtod(number.c_str(), nullptr)});
            if (at(i) == '-' && IsLetter(at(i + 1))) {
                ++i; // "10-millimeter"
            }
        } else if (IsLetter(c)) {
            std::string word;
            for (; IsLetter(at(i)) || at(i) == '\''; ++i) {
                word += text[i];
            }
            out.push_back({word});
        } else {
            if (c == '/' || c == ',' || c == '"' || c == ';') {
                out.push_back({std::string(1, c == ';' ? '.' : c)});
            } else if (c == '.' || c == '!' || c == '?' || c == '\n') {
                out.push_back({"."});
            }
            ++i;
        }
    }
    return out;
}

class NumberReader {
public:
    explicit NumberReader(std::vector<Word> words) : in_(std::move(words)) {}

    std::vector<Word> Read() {
        std::vector<Word> out;
        while (at_ < in_.size()) {
            if (const auto number = Number()) {
                out.push_back(WithUnit(*number));
                continue;
            }
            // Recognizers write "fillet to millimeters" for "two".
            const auto& word = in_[at_].text;
            if ((word == "to" || word == "too" || word == "for") && UnitNamed(Text(1)).unit != Unit::None) {
                ++at_;
                out.push_back(WithUnit(word == "for" ? 4.0 : 2.0));
                continue;
            }
            out.push_back(in_[at_++]);
        }
        ShareUnits(out);
        return out;
    }

private:
    std::string Text(std::size_t ahead) const { return at_ + ahead < in_.size() ? in_[at_ + ahead].text : "."; }
    bool Digits(std::size_t ahead) const { return at_ + ahead < in_.size() && in_[at_ + ahead].IsNumber(); }

    std::optional<double> Number() {
        const std::size_t start = at_;
        bool negative = false;
        if (Text(0) == "minus" || Text(0) == "negative") {
            negative = true;
            ++at_;
        }
        auto value = Whole();
        if (!value) {
            value = Fraction();
        } else if (Text(0) == "and" || (Digits(0) && Text(1) == "/")) { // "two and a half", "1 1/2"
            const std::size_t before = at_;
            at_ += Text(0) == "and" ? 1 : 0;
            if (const auto part = Fraction()) {
                value = *value + *part;
            } else {
                at_ = before;
            }
        }
        if (!value) {
            at_ = start;
            return std::nullopt;
        }
        return negative ? -*value : *value;
    }

    std::optional<double> Fraction() {
        static const std::map<std::string, double> kParts{{"half", 0.5},     {"quarter", 0.25},    {"quarters", 0.25},  {"third", 1.0 / 3.0}, {"thirds", 1.0 / 3.0},
                                                          {"eighth", 0.125}, {"eighths", 0.125},   {"tenth", 0.1},      {"tenths", 0.1},      {"sixteenth", 0.0625},
                                                          {"sixteenths", 0.0625}};
        if (Digits(0) && Text(1) == "/" && Digits(2) && in_[at_ + 2].number != 0.0) {
            const double value = in_[at_].number / in_[at_ + 2].number;
            at_ += 3;
            return value;
        }
        const bool article = Text(0) == "a" || Text(0) == "an";
        const auto count = SmallNumbers().find(Text(0));
        const bool counted = count != SmallNumbers().end() || Digits(0);
        const auto part = kParts.find(Text(article || counted ? 1 : 0));
        if (part == kParts.end()) {
            return std::nullopt;
        }
        const double times = Digits(0) ? in_[at_].number : counted ? count->second : 1.0;
        at_ += article || counted ? 2 : 1;
        if ((Text(0) == "of" && (Text(1) == "a" || Text(1) == "an")) || Text(0) == "a" || Text(0) == "an") {
            at_ += Text(0) == "of" ? 2 : 1; // "half an inch"
        }
        return times * part->second;
    }

    /// "Twenty five", "two hundred and ten", "12" or "twelve point five".
    std::optional<double> Whole() {
        const auto& small = SmallNumbers();
        const bool pointFirst = Text(0) == "point" && (Digits(1) || small.contains(Text(1)));
        double value = 0.0;
        if (Digits(0)) {
            if (Text(1) == "/" && Digits(2)) {
                return std::nullopt;
            }
            value = in_[at_++].number;
        } else if (!pointFirst) {
            if (!small.contains(Text(0)) || Text(0) == "oh") {
                return std::nullopt;
            }
            // "One quarter" is a fraction.
            const std::size_t start = at_;
            if (Fraction()) {
                at_ = start;
                return std::nullopt;
            }
            double group = 0.0;
            for (bool more = true; more;) {
                const auto word = small.find(Text(0));
                if (word != small.end() && Fits(group, word->second)) {
                    group += word->second;
                    ++at_;
                } else if (Text(0) == "hundred" && group > 0.0) {
                    group *= 100.0;
                    ++at_;
                } else if (Text(0) == "thousand" && group > 0.0) {
                    value += group * 1000.0;
                    group = 0.0;
                    ++at_;
                } else if (Text(0) == "and" && group >= 100.0 && small.contains(Text(1)) && Fits(group, small.at(Text(1)))) {
                    ++at_;
                } else {
                    more = false;
                }
                if (word != small.end() && word->second == 0.0) {
                    more = false;
                }
            }
            value += group;
        }
        if (Text(0) == "hundred" || Text(0) == "thousand") {
            value *= Text(0) == "hundred" ? 100.0 : 1000.0;
            ++at_;
        }
        if (Text(0) == "point" && (Digits(1) || small.contains(Text(1)))) {
            ++at_;
            std::string digits;
            while (Digits(0) || small.contains(Text(0))) {
                const double next = Digits(0) ? in_[at_].number : small.at(Text(0));
                if (next != static_cast<double>(static_cast<int>(next)) || next < 0.0 || digits.size() > 6) {
                    break;
                }
                digits += std::to_string(static_cast<int>(next));
                ++at_;
            }
            value += std::strtod(("0." + digits).c_str(), nullptr);
        }
        return value;
    }

    /// True when `next` can follow in the same number: 5 after 20, but not after 5.
    static bool Fits(double group, double next) {
        if (group == 0.0) {
            return true;
        }
        const int last = static_cast<int>(group) % 100;
        return next > 0.0 && (last == 0 || (last >= 20 && last % 10 == 0 && next < 10.0));
    }

    Word WithUnit(double value) {
        // "2 in." is a length, but "2 in diameter" is not.
        const bool isInch = Text(0) == "in" && (Text(1) == "." || Text(1) == "," || Text(1) == "by");
        const auto unit = isInch ? UnitOf{Unit::Length, kInch} : UnitNamed(Text(0));
        if (unit.unit == Unit::None) {
            return {{}, value};
        }
        ++at_;
        return {{}, value * unit.factor, unit.unit, unit.factor};
    }

    /// In "2 by 3 inches", both are inches.
    static void ShareUnits(std::vector<Word>& words) {
        for (std::size_t i = words.size(); i-- > 2;) {
            auto& first = words[i - 2];
            const auto& between = words[i - 1].text;
            if (words[i].IsNumber() && words[i].unit == Unit::Length && first.IsNumber() && first.unit == Unit::None &&
                (between == "by" || between == "x" || between == ",")) {
                first.unit = Unit::Length;
                first.number *= words[i].inUnit;
                first.inUnit = words[i].inUnit;
            }
        }
    }

    std::vector<Word> in_;
    std::size_t at_ = 0;
};

bool IsVerb(const std::string& word) {
    static const std::vector<std::string_view> kVerbs{
        "start",  "begin",  "create", "make",   "new",    "draw",   "add",    "sketch", "finish", "close",  "extrude", "cut",
        "revolve", "fillet", "round",  "chamfer", "bevel",  "shell",  "hollow", "drill",  "undo",   "redo",   "delete", "remove", "push",
        "pull",   "move",   "mirror", "pattern", "set",    "change", "select", "show",   "save",   "zoom",   "fit",    "look",   "insert", "exit", "end"};
    return std::find(kVerbs.begin(), kVerbs.end(), word) != kVerbs.end();
}

/// What a command can begin with instead of a verb.
bool IsShape(const std::string& word) {
    static const std::vector<std::string_view> kShapes{"circle", "rectangle", "square", "line", "slot", "hexagon", "polygon", "hole", "box", "cylinder", "sphere"};
    return std::find(kShapes.begin(), kShapes.end(), word) != kShapes.end();
}

/// Puts words that belong together into one: "x z plane" becomes "xz plane".
std::vector<Word> Merged(const std::vector<Word>& in) {
    static const std::map<std::string, std::string> kSame{
        {"zee", "z"}, {"zed", "z"}, {"ex", "x"}, {"why", "y"}, {"zx", "xz"}, {"yx", "xy"}, {"zy", "yz"}, {"filet", "fillet"}, {"fillets", "fillet"},
        {"philip", "fillet"}, {"phillip", "fillet"}, {"chamfers", "chamfer"}, {"champfer", "chamfer"}, {"chamber", "chamfer"},
        {"extrood", "extrude"}, {"extru", "extrude"}, {"extrud", "extrude"}, {"extrudes", "extrude"}, {"extruded", "extrude"}, {"extrusion", "extrude"}, {"plain", "plane"}, {"planes", "plane"}, {"planet", "plane"},
        {"times", "by"}, {"radii", "radius"}, {"diametre", "diameter"}, {"dia", "diameter"}, {"wholes", "holes"}, {"fillate", "fillet"}, {"fillit", "fillet"}, {"philet", "fillet"}, {"filled", "fillet"}, {"sketched", "sketch"}, {"catch", "sketch"}};
    std::vector<Word> out;
    for (const auto& word : in) {
        auto next = word;
        if (const auto same = kSame.find(word.text); same != kSame.end()) {
            next.text = same->second;
        }
        // "x" between two numbers is "by". Else it can be the first letter of a plane.
        const auto isAxis = [](const std::string& s) { return s == "x" || s == "y" || s == "z"; };
        if (!out.empty() && isAxis(next.text) && isAxis(out.back().text) && out.back().text != next.text) {
            out.back().text = std::min(out.back().text, next.text) + std::max(out.back().text, next.text);
            continue;
        }
        out.push_back(std::move(next));
    }
    for (std::size_t i = 1; i + 1 < out.size(); ++i) {
        if (out[i].text == "x" && out[i - 1].IsNumber() && out[i + 1].IsNumber()) {
            out[i].text = "by";
        }
    }
    return out;
}

} // namespace

bool Words::HasAny(std::initializer_list<std::string_view> words) const {
    return std::any_of(words.begin(), words.end(), [this](std::string_view word) { return Has(word); });
}

bool Words::HasPhrase(std::initializer_list<std::string_view> phrase) const {
    return std::search(words_.begin(), words_.end(), phrase.begin(), phrase.end(), [](const Word& a, std::string_view b) { return a.text == b; }) != words_.end();
}

bool Words::StartsWithAny(std::initializer_list<std::string_view> words) const {
    return !words_.empty() && std::find(words.begin(), words.end(), std::string_view(words_.front().text)) != words.end() && !words_.front().IsNumber();
}

std::optional<std::size_t> Words::Find(std::string_view word) const {
    for (std::size_t i = 0; i < words_.size(); ++i) {
        if (!words_[i].IsNumber() && words_[i].text == word) {
            return i;
        }
    }
    return std::nullopt;
}

std::optional<double> Words::NumberFor(std::initializer_list<std::string_view> words) const {
    const auto isFiller = [](const Word& w) { return w.text == "of" || w.text == "is" || w.text == "a" || w.text == "to" || w.text == "in" || w.text == "with" || w.text == "equals"; };
    for (const auto word : words) {
        const auto place = Find(word);
        if (!place) {
            continue;
        }
        // The number right before wins, unless it belongs to the word in front of it: "radius 5 height 20".
        if (*place > 0) {
            std::size_t i = *place - 1;
            while (i > 0 && !words_[i].IsNumber() && (words_[i].text == "in" || words_[i].text == "of" || words_[i].text == "a")) {
                --i;
            }
            const bool numberFollows = *place + 1 < words_.size() && (words_[*place + 1].IsNumber() || (isFiller(words_[*place + 1]) && *place + 2 < words_.size() && words_[*place + 2].IsNumber()));
            if (words_[i].IsNumber() && !numberFollows) {
                return words_[i].number;
            }
        }
        for (std::size_t i = *place + 1; i < words_.size(); ++i) {
            if (words_[i].IsNumber()) {
                return words_[i].number;
            }
            if (!isFiller(words_[i])) {
                break;
            }
        }
    }
    return std::nullopt;
}

std::vector<double> Words::NumbersAfter(std::string_view word, std::size_t most) const {
    std::vector<double> numbers;
    const auto place = Find(word);
    for (std::size_t i = place ? *place + 1 : words_.size(); i < words_.size() && numbers.size() < most; ++i) {
        const auto& w = words_[i];
        if (w.IsNumber()) {
            numbers.push_back(w.number);
        } else if (w.text != "," && w.text != "and" && w.text != "by" && w.text != "of" && w.text != "x" && w.text != "y" && w.text != "z" && w.text != "position") {
            break;
        }
    }
    return numbers;
}

std::vector<double> Words::NumbersBefore(std::initializer_list<std::string_view> ends) const {
    std::vector<double> numbers;
    for (const auto& w : words_) {
        if (w.IsNumber()) {
            numbers.push_back(w.number);
        } else if (std::find(ends.begin(), ends.end(), std::string_view(w.text)) != ends.end()) {
            break;
        }
    }
    return numbers;
}

std::string Words::Joined(std::size_t from) const {
    std::string text;
    for (std::size_t i = from; i < words_.size(); ++i) {
        std::string word = words_[i].text;
        if (words_[i].IsNumber()) {
            word = std::to_string(words_[i].number);
            word.erase(word.find_last_not_of('0') + 1);
            if (word.ends_with('.')) {
                word.pop_back();
            }
        } else if (word == ",") {
            continue;
        }
        text += (text.empty() ? "" : " ") + word;
    }
    return text;
}

std::vector<Words> SplitSpeech(const std::string& text) {
    const auto words = Merged(NumberReader(Tokens(Lower(text))).Read());
    std::vector<Words> commands;
    std::vector<Word> current;
    const auto end = [&]() {
        while (!current.empty() && (current.back().text == "," || current.back().text == "and")) {
            current.pop_back();
        }
        static const std::vector<std::string_view> kFiller{"please", "okay", "ok", "now", "um", "uh", "so", "well", "next", "spark", "hey", "and", ",", "just", "let's", "then", "can", "could", "you", "i", "want", "like", "would", "to"};
        // "OK" alone answers a panel.
        while (current.size() > 1 && !current.front().IsNumber() && std::find(kFiller.begin(), kFiller.end(), std::string_view(current.front().text)) != kFiller.end()) {
            current.erase(current.begin());
        }
        if (!current.empty() && current.back().text == "please" && current.size() > 1) {
            current.pop_back();
        }
        if (!current.empty()) {
            commands.emplace_back(std::move(current));
        }
        current.clear();
    };
    for (std::size_t i = 0; i < words.size(); ++i) {
        const auto& word = words[i].text;
        const bool numberNext = i + 1 < words.size() && words[i + 1].IsNumber();
        // "Sketch on the top face, circle diameter 20"
        std::size_t next = i + 1;
        while (next < words.size() && (words[next].text == "a" || words[next].text == "an" || words[next].text == "the")) {
            ++next;
        }
        const bool shapeNext = next < words.size() && current.size() > 1 && IsShape(words[next].text);
        const bool verbNext = i + 1 < words.size() && (IsVerb(words[i + 1].text) || shapeNext);
        if (!words[i].IsNumber() && (word == "." || word == "then" || ((word == "and" || word == ",") && !numberNext && verbNext && !current.empty()))) {
            end();
        } else {
            current.push_back(words[i]);
            // People say this without a pause.
            if (shapeNext && (word == "plane" || word == "face") && std::any_of(current.begin(), current.end(), [](const Word& w) { return w.text == "sketch"; })) {
                end();
            }
        }
    }
    end();
    return commands;
}

} // namespace spark3d::services::voice
