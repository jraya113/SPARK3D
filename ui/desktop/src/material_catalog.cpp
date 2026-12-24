#include "material_catalog.hpp"

#include "settings.hpp"
#include "spark3d/viewport/pbr_materials.hpp"

#include <QCoreApplication>

#include <algorithm>
#include <cmath>
#include <string_view>

namespace spark3d::ui::desktop {

namespace {

constexpr const char* kOwn = "materials/own";
constexpr const char* kFavorites = "materials/favorites";

bool CanBePainted(std::string_view group) {
    return group == "Metal" || group == "Plastic" || group == "Composite" || group == "Wood";
}

} // namespace

std::vector<AppearanceOption> AppearancesFor(const materials::Material& material) {
    std::vector<AppearanceOption> out;
    const auto add = [&out](const viewport::PbrMaterialSpec& preset) {
        out.push_back({QString::fromStdString(preset.id), QString::fromStdString(preset.displayName)});
    };
    const auto* usual = viewport::FindMaterialPreset(material.appearance);
    const AppearanceOption plain{QStringLiteral("default"), QCoreApplication::translate("Materials", "Default")};
    if (usual) {
        add(*usual);
    } else {
        out.push_back(plain);
    }
    // Paint is the usual finish of plain steel, but bare metal suits it as well.
    const std::string group = !usual ? std::string() : usual->group == "Paint" ? "Metal" : usual->group;
    for (const auto& preset : viewport::GetMaterialPresets()) {
        const bool suits = group.empty() || preset.group == group || (preset.group == "Paint" && CanBePainted(group));
        if (suits && &preset != usual) {
            add(preset);
        }
    }
    if (usual) {
        out.push_back(plain);
    }
    return out;
}

std::vector<materials::Material> OwnMaterials() {
    return materials::ReadCsv(Settings().value(QLatin1String(kOwn)).toString().toStdString());
}

void SaveOwnMaterials(const std::vector<materials::Material>& own) {
    Settings().setValue(QLatin1String(kOwn), QString::fromStdString(materials::WriteCsv(own)));
}

QStringList FavoriteMaterials() {
    return Settings()
        .value(QLatin1String(kFavorites),
               QStringList{QStringLiteral("Generic"), QStringLiteral("Aluminum 6061-T6"), QStringLiteral("Steel, Mild (A36)"),
                           QStringLiteral("Stainless Steel 304"), QStringLiteral("ABS"), QStringLiteral("PLA"),
                           QStringLiteral("Polycarbonate"), QStringLiteral("Glass, Soda Lime")})
        .toStringList();
}

void SaveFavoriteMaterials(const QStringList& names) {
    Settings().setValue(QLatin1String(kFavorites), names);
}

std::optional<materials::Material> FindMaterial(const QString& name) {
    const std::string wanted = name.toStdString();
    const auto own = OwnMaterials();
    if (const auto it = std::find_if(own.begin(), own.end(), [&wanted](const auto& m) { return m.name == wanted; }); it != own.end()) {
        return *it;
    }
    if (const auto* found = materials::Find(wanted)) {
        return *found;
    }
    return std::nullopt;
}

std::optional<materials::Material> MaterialInside(const std::map<std::string, std::string>& properties) {
    const auto name = properties.find(kMaterialKey);
    const auto values = properties.find(kMaterialDataKey);
    if (name != properties.end() && values != properties.end()) {
        return materials::ReadCsv(values->second, name->second);
    }
    return std::nullopt;
}

std::optional<materials::Material> MaterialOf(const std::map<std::string, std::string>& properties) {
    if (auto inside = MaterialInside(properties)) {
        return inside;
    }
    const auto name = properties.find(kMaterialKey);
    return name == properties.end() ? std::nullopt : FindMaterial(QString::fromStdString(name->second));
}

std::optional<materials::Material> MaterialOf(const std::map<std::string, std::string>& properties, const std::string& name) {
    auto named = properties;
    named[kMaterialKey] = name;
    return MaterialOf(named);
}

bool NamesMaterial(const std::string& name) {
    const QString text = QString::fromStdString(name).simplified();
    return !text.isEmpty() && !text.contains(QLatin1String("not specified"), Qt::CaseInsensitive);
}

std::optional<materials::Material> MaterialFromOtherProgram(const std::string& name, double density) {
    if (!NamesMaterial(name)) {
        return std::nullopt;
    }
    const QString wanted = QString::fromStdString(name).simplified();
    auto known = FindMaterial(wanted);
    constexpr double kSame = 0.05; // Sources differ by some percent.
    if (known && (density <= 0.0 || std::abs(known->density - density) <= kSame * known->density)) {
        return known;
    }
    materials::Material out;
    out.name = wanted.toStdString();
    if (known) {
        out.name += " (" + NumberText(density).toStdString() + " kg/m\u00b3)";
    }
    out.category = "Other";
    out.density = density;
    return materials::Problem(out).empty() ? std::optional(std::move(out)) : std::nullopt;
}

QString NumberText(double value) {
    const double size = std::abs(value);
    if (size != 0.0 && (size < 1.0e-3 || size >= 1.0e7)) {
        return QString::number(value, 'g', 4);
    }
    return QString::number(value, 'g', size >= 1.0e4 ? 7 : size >= 1.0e3 ? 5 : 4);
}

} // namespace spark3d::ui::desktop
