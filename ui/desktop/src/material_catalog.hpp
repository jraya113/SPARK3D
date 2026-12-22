#pragma once

#include <vector>

namespace spark3d::ui::desktop {

struct AppearanceOption {
    const char* id;
    const char* label;
};

struct MaterialDef {
    const char* name;
    double densityKgM3;
    const char* defaultAppearanceId;
    std::vector<AppearanceOption> allowedAppearances;
};

[[nodiscard]] const std::vector<MaterialDef>& MaterialCatalog();

} // namespace spark3d::ui::desktop
