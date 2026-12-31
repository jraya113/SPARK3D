#pragma once

#include <array>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

// Materials with their physical properties. Zero Qt dependencies.
namespace spark3d::materials {

/// The values are the ones at room temperature, unless the note says otherwise. A value that no
/// source gives is empty. It is never a guess.
struct Material {
    std::string id;                            // Stays the same when the name changes. Empty for a material of the user
    std::string name;                          // Unique
    std::string category;                      // One of Categories(), or a word of the user
    std::string designation;                   // Numbers in standards, chemical formula or scientific name
    std::string condition;                     // Heat treatment, moisture and so on
    double density = 0.0;                      // kg/m3
    std::optional<double> youngsModulus;       // MPa. For wood and layers, along the grain
    std::optional<double> youngsModulusAcross; // MPa. Only where it differs
    std::optional<double> shearModulus;        // MPa
    std::optional<double> poissonRatio;
    std::optional<double> yieldStrength;       // MPa
    std::optional<double> tensileStrength;     // MPa
    std::optional<double> compressiveStrength; // MPa
    std::optional<double> bendingStrength;     // MPa
    std::optional<double> elongation;          // Percent, at break
    std::optional<double> conductivity;        // W/(m K)
    std::optional<double> specificHeat;        // J/(kg K)
    std::optional<double> expansion;           // 1/K
    std::optional<double> meltingPoint;        // Degrees Celsius
    std::optional<double> resistivity;         // Ohm m
    std::string appearance;                    // Id of the usual finish in the 3D view
    std::string source;                        // Keys of Sources(), separated by spaces, or free text
    std::string note;
    std::vector<std::string> aliases; // Other names that find it, such as those in older documents
    /// From fatigue tests of smooth samples: how often a load can go back and forth, and its stress in MPa to
    /// each side. The cycles grow and the stress falls. Empty for most materials.
    std::vector<std::array<double, 2>> fatigue;

    bool operator==(const Material&) const = default;
};

/// Where values come from.
struct Source {
    std::string key;
    std::string title;
    std::string license;
    std::string url;
};

/// One number of a material, for lists and forms.
struct Property {
    const char* key;   // The name of the column in files
    const char* label; // English
    const char* unit;  // UTF-8. Empty for a plain number
    std::optional<double> Material::*value;
    double scale = 1.0; // The shown number is the stored one times this
};

/// Every number except the density, in the order to show them.
[[nodiscard]] std::span<const Property> Properties();

/// The materials that come with SPARK3D, sorted by category.
[[nodiscard]] const std::vector<Material>& Library();
/// The categories of Library() in the order to show them.
[[nodiscard]] const std::vector<std::string>& Categories();
[[nodiscard]] const std::vector<Source>& Sources();

/// Finds a material of Library() by its name, id or one of its other names. Case does not matter.
[[nodiscard]] const Material* Find(std::string_view name);

/// True when every word of `words` is in the name, category, designation, condition or other names.
[[nodiscard]] bool Matches(const Material& material, std::string_view words);

/// The titles of the sources of the material, or its own text when that names none.
[[nodiscard]] std::string SourceText(const Material& material);

/// What is wrong with the values, in English, or nothing.
[[nodiscard]] std::string Problem(const Material& material);

/// A table in CSV form with the names of the columns first. ReadCsv reads it back.
[[nodiscard]] std::string WriteCsv(std::span<const Material> materials);
/// The usable rows of a table. Unknown columns and rows with a problem are left out.
[[nodiscard]] std::vector<Material> ReadCsv(std::string_view text);
/// The material with exactly this name in such a table, which is how a document keeps its values.
[[nodiscard]] std::optional<Material> ReadCsv(std::string_view text, std::string_view name);

} // namespace spark3d::materials
