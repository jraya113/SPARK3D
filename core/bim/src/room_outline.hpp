#pragma once

#include "polygon.hpp"
#include "spark3d/bim/rooms.hpp"

#include <memory>
#include <vector>

namespace spark3d::bim {

/// The faces of all walls as a net of lines, to find the spaces between them
class WallNet {
public:
    WallNet(const std::vector<IfcElement>& elements, double height);
    /// Each wall at the middle of its own height
    explicit WallNet(const std::vector<IfcElement>& elements);
    ~WallNet();
    WallNet(WallNet&&) noexcept;
    WallNet& operator=(WallNet&&) noexcept;

    /// The points get this height.
    [[nodiscard]] Result<Outline> Around(const Point2& at, double z) const;

    /// Around the largest group of walls that touch or overlap, counterclockwise. Empty without walls.
    [[nodiscard]] Loop OuterEdge() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/// How high above the floor of a room its walls are looked at
inline constexpr double kRoomCut = 0.5;

/// A point well inside
[[nodiscard]] Point2 InnerPoint(const Outline& outline);

/// Gives all rooms that follow their walls their outline. Those whose walls leave a gap keep the old one.
void UpdateRooms(std::vector<IfcElement>& elements);

} // namespace spark3d::bim
