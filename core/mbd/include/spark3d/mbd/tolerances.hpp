#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <array>
#include <optional>
#include <string>
#include <string_view>

namespace spark3d::mbd {

/// How far a size may be off, in millimetres or degrees. Both are added to the size.
struct Limits {
    double upper = 0.0;
    double lower = 0.0;

    [[nodiscard]] double Width() const noexcept { return upper - lower; }
    [[nodiscard]] double Middle() const noexcept { return 0.5 * (upper + lower); }
    bool operator==(const Limits&) const = default;
};

/// The limits of a tolerance class of ISO 286, such as "H7" for a hole or "g6" for a shaft, at a size
/// up to 500 mm. Knows the classes c to s and C to S (without j), with the grades 5 to 13.
[[nodiscard]] kernel::Result<Limits> FitLimits(std::string_view fit, double size);

/// What the sizes without a tolerance of their own may be off. Saved by name, see GeneralToleranceKey.
enum class GeneralTolerance {
    None,
    Fine, // The four classes of ISO 2768-1
    Medium,
    Coarse,
    VeryCoarse,
    WeldedA, // The four classes of ISO 13920, for welded parts
    WeldedB,
    WeldedC,
    WeldedD,
    ByDecimals, // As many as the size is written with, see DecimalTolerances
};

/// Plus and minus this much for sizes with 0, 1, 2 and 3 digits after the point, in millimetres, and for
/// angles in degrees. 0 for no tolerance.
struct DecimalTolerances {
    std::array<double, 4> lengths{};
    double angle = 0.0;
    bool operator==(const DecimalTolerances&) const = default;
};
inline constexpr std::array kGeneralTolerances{
    GeneralTolerance::None, GeneralTolerance::Fine, GeneralTolerance::Medium, GeneralTolerance::Coarse,
    GeneralTolerance::VeryCoarse, GeneralTolerance::WeldedA, GeneralTolerance::WeldedB, GeneralTolerance::WeldedC,
    GeneralTolerance::WeldedD, GeneralTolerance::ByDecimals};

/// The name in files, such as "medium".
[[nodiscard]] const char* GeneralToleranceKey(GeneralTolerance value);
/// How a drawing names it, such as "ISO 2768-m". Empty for None
/// and ByDecimals.
[[nodiscard]] const char* GeneralToleranceText(GeneralTolerance value);
/// Plus and minus this many millimetres. Nothing outside the sizes that the class covers,
/// and for ByDecimals.
[[nodiscard]] std::optional<double> GeneralLength(GeneralTolerance value, double length);
/// Plus and minus this many degrees. `leg` is the length of the shorter side of the angle.
[[nodiscard]] std::optional<double> GeneralAngle(GeneralTolerance value, double leg);

} // namespace spark3d::mbd
