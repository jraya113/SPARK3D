#pragma once

#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/kernel/sketch_profile.hpp"

#include <vector>

// Outlines that the wheels of belts, chains and tracks share. All in mm, around the origin.
namespace spark3d::generators {

[[nodiscard]] kernel::Vec2 Polar(double radius, double angle);

/// A closed outline that is drawn curve by curve.
class Loop {
public:
    void To(const kernel::Vec2& to);
    /// An arc around `center`, counter-clockwise or clockwise.
    void Around(const kernel::Vec2& center, const kernel::Vec2& to, bool left);
    void Close() { To(first_); }
    std::vector<kernel::ProfileCurve> curves;

private:
    kernel::Vec2 first_{}, at_{};
    bool started_ = false;
};

/// The radius on which the pins of a chain lie.
[[nodiscard]] double ChainRadius(double pitch, int teeth);

/// A sprocket with the tooth form of ISO 606, for rollers of `rollerDiameter`. Its teeth end at the radius
/// `tip`, and the first gap lies at the angle `turn`.
[[nodiscard]] kernel::Result<std::vector<kernel::ProfileCurve>> SprocketOutline(double pitch, double rollerDiameter, int teeth, double tip,
                                                                                double turn);

} // namespace spark3d::generators
