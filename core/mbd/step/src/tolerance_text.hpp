#pragma once

#include "spark3d/drawing/drawing.hpp"
#include "spark3d/io/step_annotation.hpp"

#include <functional>
#include <optional>
#include <string>

// Between the texts of a tolerance on the model, such as "0.1(M)(P)20", and what a STEP file says.
namespace spark3d::mbd {

/// Writes a length of the file, which is in mm, in the unit of the part.
using LengthText = std::function<std::string(double)>;

[[nodiscard]] std::string ValueText(const io::StepTolerance& tolerance, const LengthText& length);
/// `letter` is the one that the datum has in the document.
[[nodiscard]] std::string DatumText(const io::StepDatum& datum, const std::string& letter, const LengthText& length);
/// Such as "DATUM TARGET A1, \u00d810".
[[nodiscard]] std::string TargetText(const io::StepTarget& target, const std::string& letter, const LengthText& length);
/// Reads such a text again, without the place. Nothing for any other text, and for an area.
[[nodiscard]] std::optional<io::StepTarget> TargetFromText(const std::string& text, double unit);

/// Nothing when the texts say something that a STEP file has no word for, such as "0.1 FROM A TO B". `unit` is the
/// length of the part's unit in mm.
[[nodiscard]] std::optional<io::StepTolerance> ToFile(const drawing::GeometricTolerance& from, double unit);

} // namespace spark3d::mbd
