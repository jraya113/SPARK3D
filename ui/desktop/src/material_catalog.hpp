#pragma once

#include "spark3d/materials/material_library.hpp"

#include <QString>
#include <QStringList>

#include <map>
#include <optional>
#include <string>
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

/// The material that a file names in the properties of its document, with the values that came in the
/// file. An older file only has the name of a material of the library.
[[nodiscard]] std::optional<materials::Material> MaterialOf(const std::map<std::string, std::string>& properties);
/// The values of a material that came in a file, or nothing when the file only has the name.
[[nodiscard]] std::optional<materials::Material> MaterialInside(const std::map<std::string, std::string>& properties);

/// The same for any material that is used in the document, by its name.
[[nodiscard]] std::optional<materials::Material> MaterialOf(const std::map<std::string, std::string>& properties,
                                                            const std::string& name);

/// The keys of the material in the properties of a document
inline constexpr const char* kMaterialKey = "material";
inline constexpr const char* kMaterialDataKey = "materialData"; // A table of materials::WriteCsv

/// The number as a person writes it, such as "68.9" or "1.72e-8".
[[nodiscard]] QString NumberText(double value);

} // namespace spark3d::ui::desktop
