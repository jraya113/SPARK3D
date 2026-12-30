#pragma once

#include "spark3d/document/custom_parts.hpp"

#include <QString>

// Where the user's own parts of the Content Center are.
namespace spark3d::ui::desktop {

/// The one that the user chose, or else one beside the settings of the program.
[[nodiscard]] QString CustomPartsPlace();
/// An empty text goes back to the usual one.
void SetCustomPartsPlace(const QString& folder);
[[nodiscard]] document::CustomPartFolder CustomParts();

/// The address of a custom part that was placed last, so that the panel starts with it. Empty after a standard part.
[[nodiscard]] QString LastCustomPart();
void SetLastCustomPart(const QString& file);

} // namespace spark3d::ui::desktop
