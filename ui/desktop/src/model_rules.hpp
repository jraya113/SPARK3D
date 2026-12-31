#pragma once

#include "spark3d/document/model_checks.hpp"

#include <vector>

namespace spark3d::ui::desktop {

/// The rules that the user chose for all models on this computer, or else the usual ones.
[[nodiscard]] std::vector<document::ModelCheck> KeptModelRules();
void KeepModelRules(const std::vector<document::ModelCheck>& rules);

} // namespace spark3d::ui::desktop
