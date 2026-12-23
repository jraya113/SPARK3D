#pragma once

#include "spark3d/kernel/kernel_types.hpp"

namespace spark3d::generators {

/// The numbers are stored in saved documents, so append and never reorder.
enum class SealUse { Static,   // Around a shaft or in a bore that does not move
                     Moving,   // A piston or rod that slides
                     Flat };   // Between two flat faces, pressed together

/// The groove for an O-ring, in mm.
struct SealGroove {
    double depth = 0.0;
    double width = 0.0;
    double corner = 0.0;     // Radius at the bottom
    double squeeze = 0.0;    // How much the ring is pressed together, in percent of its thickness
    double fill = 0.0;       // How much of the groove it fills then, in percent
};
/// For a ring of this thickness. The gap between the two parts counts as nothing.
[[nodiscard]] kernel::Result<SealGroove> GrooveFor(double thickness, SealUse use);

/// The ring that groove takes: around a shaft it is stretched by 2 %, and in a bore it is pressed outwards.
/// `diameter` is of the shaft or bore, or the middle of a groove in a flat face. Returns the inner diameter.
[[nodiscard]] double RingFor(double diameter, double thickness, SealUse use, bool inBore);

/// Around the Z axis, with the middle of the ring at Z = 0. For a flat face, the face is there and the groove
/// goes down.
[[nodiscard]] kernel::Result<kernel::Shape> MakeSealGroove(double diameter, double thickness, SealUse use, bool inBore);
/// The ring as it lies in the groove, without the pressure of the other part.
[[nodiscard]] kernel::Result<kernel::Shape> MakeSealRing(double diameter, double thickness, SealUse use, bool inBore);

} // namespace spark3d::generators
