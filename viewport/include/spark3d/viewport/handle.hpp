#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <string>

namespace spark3d::viewport {

/// An arrow in the 3D view that sets a number of a command when it is dragged. It keeps its size on
/// the screen and is drawn over the model.
struct Handle {
    enum class Kind {
        Distance, // Moves along a line
        Angle,    // Turns around an axis
    };

    std::string id;
    Kind kind = Kind::Distance;
    kernel::Vec3 origin{};               // Where the number is zero. For an angle, on the axis
    kernel::Vec3 direction{0.0, 0.0, 1.0}; // Of length one: the way it grows, or the axis
    kernel::Vec3 arm{1.0, 0.0, 0.0};     // For an angle: from the axis to where the number is zero
    double value = 0.0;                  // In mm or degrees
    double travel = 1.0; // How far the arrow moves for each mm, such as 0.5 for half of a length
    bool atOrigin = false; // The arrow stays at `origin`, because the model shows the number elsewhere

    /// Where the arrow starts.
    [[nodiscard]] kernel::Vec3 Place() const;
    /// The way that it points, of length one.
    [[nodiscard]] kernel::Vec3 Way() const;
};

/// The step that a drag rounds to, so that the number is a round one but follows the pointer: 1, 2
/// or 5 times a power of ten, just above the size of a pixel.
[[nodiscard]] double DragStep(double pixelSize);

} // namespace spark3d::viewport
