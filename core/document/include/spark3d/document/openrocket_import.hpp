#pragma once

#include "spark3d/document/document_state.hpp"
#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/rocketry/flight_setup.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace spark3d::document {

/// A rocket from an OpenRocket design as the history of a new document.
struct ImportedRocket {
    std::string name;
    DocumentState state;
    rocketry::FlightSetup flight;
    std::vector<std::string> notes; ///< What differs from the design, in plain words.
};

/// Turns the bytes of an OpenRocket file (`.ork`) into rocket parts that can be changed. The motor
/// comes from `motors`, because the file only names it.
[[nodiscard]] kernel::Result<ImportedRocket> ImportOpenRocket(std::string_view bytes,
                                                              const std::vector<rocketry::Motor>& motors);

} // namespace spark3d::document
