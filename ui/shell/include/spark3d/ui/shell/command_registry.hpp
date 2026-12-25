#pragma once

#include <array>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::ui::shell {

/// Selection categories derived from IVtkTools_ShapePicker hits.
enum class SelectionContext {
    None,
    PlanarFace,
    CylindricalFace,
    Edge,
    SketchProfile,
    SolidBody,
};

/// Active UI workbench context.
enum class WorkbenchContext {
    Part,
    ActiveSketch,
    Assembly,
};

/// Single authoritative definition of a modeling, sketch, assembly, or viewport command.
/// Shared by /ui/desktop (Ribbon, QAT, 8-Sector Marking Menu) and /ui/tablet (QML floating menu).
struct CommandDef {
    std::string id;
    std::string label;
    std::string iconName; // A drawing in ui/icons
    std::string shortcut;
    bool sketchOnly = false;
    bool destructive = false;
    std::function<bool(SelectionContext, WorkbenchContext)> isValidFor;
};

/// Centralized command registry defining every SPARK3D action once.
class CommandRegistry {
public:
    CommandRegistry();

    [[nodiscard]] static const CommandRegistry& Instance();

    [[nodiscard]] const std::vector<CommandDef>& AllCommands() const noexcept { return commands_; }
    [[nodiscard]] const CommandDef* FindById(std::string_view id) const;

    /// Returns ONLY commands valid for the given selection & workbench context.
    [[nodiscard]] std::vector<const CommandDef*> GetCommandsForSelection(
        SelectionContext selection,
        WorkbenchContext workbench = WorkbenchContext::Part) const;

    /// Returns exactly 8 radial Marking Menu sectors (0=N, 1=NE, 2=E, 3=SE, 4=S, 5=SW, 6=W, 7=NW)
    /// tailored to the active context.
    [[nodiscard]] std::array<std::string, 8> GetMarkingMenuSectors(
        SelectionContext selection,
        WorkbenchContext workbench = WorkbenchContext::Part) const;

    /// Maps a screen-space vector (dx, dy where +x is right and +y is down) from the menu center
    /// into one of 8 radial sectors (0=N, 1=NE, 2=E, 3=SE, 4=S, 5=SW, 6=W, 7=NW).
    [[nodiscard]] static int SectorIndexForVector(double dx, double dy) noexcept;

    /// Maps a clockwise compass angle in degrees (0=N, 90=E, 180=S, 270=W) into sector [0..7].
    [[nodiscard]] static int SectorIndexForAngleDeg(double clockwiseFromNorthDeg) noexcept;

private:
    void RegisterDefaults();
    std::vector<CommandDef> commands_;
};

/// The keys that start a command as SPARK3D comes, or nothing. Takes the id of a registered command, or the
/// name of a button that has keys without being in the registry.
[[nodiscard]] std::string_view StandardKeysOf(std::string_view id);

} // namespace spark3d::ui::shell
