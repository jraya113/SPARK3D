#pragma once

#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::services::voice {

enum class Unit { None, Length, Angle };

/// A word in lower case, or a number. Lengths are in millimeters.
struct Word {
    std::string text; // Empty for a number
    double number = 0.0;
    Unit unit = Unit::None;
    double inUnit = 1.0; // Millimeters in the unit that was said

    [[nodiscard]] bool IsNumber() const { return text.empty(); }
};

/// The words of one command, with questions about them.
class Words {
public:
    Words() = default;
    explicit Words(std::vector<Word> words) : words_(std::move(words)) {}

    [[nodiscard]] const std::vector<Word>& All() const { return words_; }
    [[nodiscard]] bool Has(std::string_view word) const { return Find(word).has_value(); }
    [[nodiscard]] bool HasAny(std::initializer_list<std::string_view> words) const;
    /// True when these words follow each other, such as "through all".
    [[nodiscard]] bool HasPhrase(std::initializer_list<std::string_view> phrase) const;
    [[nodiscard]] bool StartsWithAny(std::initializer_list<std::string_view> words) const;
    [[nodiscard]] std::optional<std::size_t> Find(std::string_view word) const;

    /// The number that belongs to one of these words, on either side of it: "diameter of 5" or
    /// "5 millimeters in diameter".
    [[nodiscard]] std::optional<double> NumberFor(std::initializer_list<std::string_view> words) const;
    /// The numbers right after `word`, up to `most`, across "by", "and" and "of".
    [[nodiscard]] std::vector<double> NumbersAfter(std::string_view word, std::size_t most) const;
    /// All numbers up to one of these words.
    [[nodiscard]] std::vector<double> NumbersBefore(std::initializer_list<std::string_view> ends) const;
    [[nodiscard]] std::string Joined(std::size_t from = 0) const;

private:
    std::vector<Word> words_;
};

/// Splits speech into commands and turns number words and units into numbers.
[[nodiscard]] std::vector<Words> SplitSpeech(const std::string& text);

} // namespace spark3d::services::voice
