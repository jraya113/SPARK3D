#pragma once

#include "spark3d/materials/material_library.hpp"

#include <QString>
#include <QStringList>

#include <optional>
#include <vector>

// What the desktop adds to the library of materials: the user's own ones, the favorites and the
// finishes that suit each material.
namespace spark3d::ui::desktop {

struct AppearanceOption {
    QString id;
    QString label;
};

/// The finishes that a body of this material can have, the usual one first.
[[nodiscard]] std::vector<AppearanceOption> AppearancesFor(const materials::Material& material);

/// The materials that the user made. They are kept between sessions.
[[nodiscard]] std::vector<materials::Material> OwnMaterials();
void SaveOwnMaterials(const std::vector<materials::Material>& own);

/// The names in the list above the 3D view.
[[nodiscard]] QStringList FavoriteMaterials();
void SaveFavoriteMaterials(const QStringList& names);

/// An own material with this name, or else the one of the library.
[[nodiscard]] std::optional<materials::Material> FindMaterial(const QString& name);

/// The number as a person writes it, such as "68.9" or "1.72e-8".
[[nodiscard]] QString NumberText(double value);

} // namespace spark3d::ui::desktop
