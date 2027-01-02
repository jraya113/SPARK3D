#pragma once

#include "spark3d/drawing/drawing.hpp"
#include "spark3d/io/step_annotation.hpp"
#include "spark3d/mbd/product_data.hpp"

#include <array>
#include <string_view>
#include <utility>

// What the texts in a STEP file start with that Spark Designer can read again.
namespace spark3d::mbd {

inline constexpr std::string_view kGeneral = kGeneralToleranceName;
inline constexpr std::string_view kNote = io::kNoteText;
inline constexpr std::string_view kTexture = "Surface texture: ";
inline constexpr std::string_view kWeld = "Weld: ";
inline constexpr std::string_view kHole = "Hole: ";                           // What a size says about the rest of its hole
inline constexpr std::string_view kStepOfHole = "Said by the callout of the hole"; // Of a size without a picture

inline constexpr std::array<std::pair<drawing::SurfaceProcess, std::string_view>, 2> kProcesses{
    {{drawing::SurfaceProcess::Any, ", any process"}, {drawing::SurfaceProcess::NotMachined, ", no material removed"}}};

} // namespace spark3d::mbd
