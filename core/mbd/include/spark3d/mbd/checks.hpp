#pragma once

#include "spark3d/mbd/annotations.hpp"

#include <string>
#include <vector>

namespace spark3d::mbd {

/// Something about the annotations that is wrong, or worth a look.
struct Finding {
    enum class Level { Error,   // Nobody can make or measure the part from this
                       Warning, // Probably not what was meant
                       Hint };
    Level level = Level::Error;
    int annotation = 0; // 0 when it is about the part
    std::string text;
    std::vector<Reference> faces; // That it is about
};

/// Whether a geometric tolerance of this kind says how far a face may be off by itself, without datums.
[[nodiscard]] bool IsFormTolerance(drawing::Characteristic what);
/// Whether it must name a datum.
[[nodiscard]] bool NeedsDatum(drawing::Characteristic what);
/// The number in a tolerance such as "0.1(M)". Nothing when there is none.
[[nodiscard]] std::optional<double> ToleranceValue(const std::string& text, double unit = 1.0);
/// The letter of a datum such as "B(M)".
[[nodiscard]] std::string DatumLetter(const std::string& text);

/// Looks for errors in the annotations, the most serious ones first. The rules are those that ISO 1101
/// and ASME Y14.5 have in common, unless the text says otherwise.
[[nodiscard]] std::vector<Finding> Check(const AnnotationSet& set, const PartFeatures& part);

} // namespace spark3d::mbd
