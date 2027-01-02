#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace spark3d::ui::shell {

/// Which kind of work the ribbon is set up for.
enum class Trade { General, Mechanical, SheetMetal, Printing, Aerospace, Building };
/// How many of the commands show.
enum class Level { Simple, Advanced, Expert };

/// A trade or a level, for the user to choose from. The texts are English and are translated where they are shown.
struct PresetInfo {
    const char* id; // Kept in the settings
    const char* label;
    const char* purpose;
};
/// In the order of the enumerations.
[[nodiscard]] const std::vector<PresetInfo>& Trades();
[[nodiscard]] const std::vector<PresetInfo>& Levels();
/// What was kept. General or Expert, which show everything, when it is not known.
[[nodiscard]] Trade TradeFrom(std::string_view id);
[[nodiscard]] Level LevelFrom(std::string_view id);

/// Whether the ribbon shows a tab, a panel of it or a button in a panel. `place` is "Tab",
/// "Tab/Panel" or "Tab/Panel/objectName", with the English names. Hiding takes nothing away: the command
/// search and the keys still have every command. Places that no preset names are shown.
[[nodiscard]] bool ShowsPlace(Trade trade, Level level, std::string_view place);
/// The tab that a part begins with.
[[nodiscard]] std::string_view FirstPartTab(Trade trade);
/// Every place that a preset names, so that a test can look for them in the ribbon.
[[nodiscard]] std::vector<std::string> NamedPlaces();

} // namespace spark3d::ui::shell
