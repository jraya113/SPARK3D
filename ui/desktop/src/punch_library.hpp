#pragma once

#include "spark3d/document/sketch_data.hpp"

#include <QString>

#include <vector>

namespace spark3d::ui::desktop {

/// A punch shape that the user keeps for all parts, in the settings of the program.
struct KeptPunch {
    QString name;
    document::SketchData outline;
};

[[nodiscard]] std::vector<KeptPunch> KeptPunches();
void KeepPunches(const std::vector<KeptPunch>& punches);

/// A sketch without what ties it to its part: formulas, edges of the model and pictures.
[[nodiscard]] document::SketchData OutlineOnly(document::SketchData sketch);

} // namespace spark3d::ui::desktop
