#pragma once

#include "spark3d/electronics/device.hpp"

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::electronics {

/// Where a device came from, so that changes in KiCad can be brought in later.
struct BoardSource {
    std::string file; // The KiCad board, with "/"
    /// Where the middle of the board outline lies in the model. Not at the origin once the outline has
    /// grown to one side, because everything else stays where it was.
    kernel::Vec2 middle{};
    /// The features that hold the shapes, by the reference of their component, and "Board". A shape
    /// that the user deleted stays in the list, so that an update does not bring it back.
    std::map<std::string, std::string> features;
};

/// What the history of a document keeps about its board, so that undoing an update also brings back
/// the old components and connections. In a file, the device has a place of its own instead.
struct BoardRecord {
    BoardSource source;
    std::optional<Device> device;
};
[[nodiscard]] std::string Serialize(const BoardRecord& record);
/// Of a text that cannot be read, nothing.
[[nodiscard]] BoardRecord ParseBoardRecord(std::string_view text);

/// Where the middle of the changed board has to lie so that what did not move on it stays where it
/// is in the model, also when the whole board was moved on the KiCad sheet. `now` has its middle at
/// the origin.
[[nodiscard]] kernel::Vec2 MiddleAfter(const Device& before, const kernel::Vec2& middleBefore, const Device& now);

/// Moves all components and pins.
void Move(Device& device, const kernel::Vec2& by);

struct BoardChange {
    enum class Kind { Added, Removed, Moved, Value, Package, Connections, Size };
    Kind kind = Kind::Added;
    std::string reference{}; // Empty for the board itself
    std::string before{};    // Values, packages and names of connections
    std::string after{};
    double distance = 0.0; // Of a move
    bool turned = false;

    bool operator==(const BoardChange&) const = default;
};

/// What is different, in the order of the references. Both devices have the same origin.
[[nodiscard]] std::vector<BoardChange> CompareBoards(const Device& before, const Device& after);

} // namespace spark3d::electronics
