#pragma once

#include <span>
#include <string_view>

namespace spark3d::ui::tablet {

/// A button of the desktop's Building tab on the tablet.
struct BuildingPlace {
    std::string_view command; // The name of the button
    const char* icon;
    const char* group; // In the Building menu. Null where the tablet has no use for it
    const char* label = nullptr; // Where the ribbon's label only makes sense beside its group
};

/// Null for a button of another tab
[[nodiscard]] const BuildingPlace* BuildingPlaceOf(std::string_view command);

/// The groups of the Building menu in the order of the work, for translation in "TabletMenu"
[[nodiscard]] std::span<const char* const> BuildingGroups();

} // namespace spark3d::ui::tablet
