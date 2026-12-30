#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace spark3d::machining {

struct Word {
    char letter = ' '; // Always a capital
    double value = 0.0;
};

struct Line {
    int number = 0; // From 1
    std::vector<Word> words;
    std::string problem; // Why the line cannot be read

    [[nodiscard]] const Word* Find(char letter) const noexcept;
};

/// The lines that hold anything besides remarks
[[nodiscard]] std::vector<Line> SplitProgram(std::string_view text, int& lines);

} // namespace spark3d::machining
