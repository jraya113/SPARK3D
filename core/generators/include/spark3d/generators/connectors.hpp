#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <string>

namespace spark3d::generators {

/// Plain plugs for the ends of a cable. They take the room of a real one, but follow no maker's drawing.
enum class ConnectorKind { None, OneRow, TwoRows, Round };
inline constexpr int kConnectorKinds = 4;

struct ConnectorSpec {
    ConnectorKind kind = ConnectorKind::OneRow;
    int wires = 1;       // That end in it. Two rows have an even number of places.
    double pitch = 2.54; // From one contact to the next, in mm
    double cable = 2.0;  // Diameter of the bundle that comes in from behind
};

/// From the front to the back.
[[nodiscard]] double ConnectorLength(double pitch);
/// How far the front of the bundle stays behind the front of the connector.
[[nodiscard]] double ConnectorDepth(double pitch);
/// Such as "Connector 2 x 3, 2.54 mm".
[[nodiscard]] std::string ConnectorName(const ConnectorSpec& spec);
/// A plug whose front lies at `front` and looks along `out`.
[[nodiscard]] kernel::Result<kernel::Shape> MakeConnector(const ConnectorSpec& spec, const kernel::Vec3& front,
                                                          const kernel::Vec3& out);

} // namespace spark3d::generators
