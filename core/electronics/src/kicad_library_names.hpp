#pragma once

#include "spark3d/electronics/kicad_libraries.hpp"

#include <string_view>

namespace spark3d::electronics {

/// Whether one of the libraries that come with KiCad has this name.
[[nodiscard]] bool IsNameOfKicad(KicadLibraryKind kind, std::string_view name);

} // namespace spark3d::electronics
