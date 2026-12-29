#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::ui::shell {

/// One command as the search sees it.
struct SearchableCommand {
    std::string label;
    std::string place;  // The ribbon tab or menu
    std::string keys;   // Such as CH or Ctrl+S
    std::string tip;    // What it does, in a sentence
    bool usable = true; // Comes before an equally good one that cannot run now
};

/// How well a command fits what was typed. 0 when it does not. Every typed word has to fit somewhere: in the
/// name, in another word for the command (such as "round" for Fillet), in its description or in its tab.
/// Slips such as "filet" or "chmafer" still fit.
[[nodiscard]] double MatchScore(std::string_view typed, const SearchableCommand& command);

/// The places in `commands` of those that fit, the best first.
[[nodiscard]] std::vector<std::size_t> FindCommands(std::string_view typed, const std::vector<SearchableCommand>& commands,
                                                    std::size_t limit = 12);

/// The names of all commands for which the search knows other words.
[[nodiscard]] std::vector<std::string_view> CommandsWithOtherWords();

} // namespace spark3d::ui::shell
