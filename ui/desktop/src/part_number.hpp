#pragma once

#include "spark3d/ui/sheets/drawn_document.hpp"

#include <string>

namespace spark3d::ui::desktop {

/// The part number that every list and drawing uses for a body.
[[nodiscard]] inline std::string PartNumber(const std::string& bodyId) {
    return sheets::PartNumberOfBody(bodyId);
}

} // namespace spark3d::ui::desktop
