#include "spark3d/materials/material_library.hpp"

#include "spark3d/constants/physical_constants.hpp"

#include "material_data.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <locale>
#include <sstream>
#include <unordered_map>
#include <utility>

namespace spark3d::materials {

namespace {

constexpr std::array kProperties{
    Property{"youngs", "Young's modulus", "GPa", &Material::youngsModulus, 1.0e-3},
    Property{"youngs_across", "Young's modulus across", "GPa", &Material::youngsModulusAcross, 1.0e-3},
    Property{"shear", "Shear modulus", "GPa", &Material::shearModulus, 1.0e-3},
    Property{"poisson", "Poisson's ratio", "", &Material::poissonRatio},
    Property{"yield", "Yield strength", "MPa", &Material::yieldStrength},
    Property{"tensile", "Tensile strength", "MPa", &Material::tensileStrength},
    Property{"compressive", "Compressive strength", "MPa", &Material::compressiveStrength},
    Property{"bending", "Bending strength", "MPa", &Material::bendingStrength},
    Property{"elongation", "Elongation at break", "%", &Material::elongation},
    Property{"conductivity", "Thermal conductivity", "W/(m·K)", &Material::conductivity},
    Property{"specific_heat", "Specific heat", "J/(kg·K)", &Material::specificHeat},
    Property{"expansion", "Thermal expansion", "µm/(m·K)", &Material::expansion, 1.0e6},
    Property{"melting", "Melting point", "°C", &Material::meltingPoint},
    Property{"resistivity", "Electrical resistivity", "Ω·m", &Material::resistivity},
};

struct TextColumn {
    const char* key;
    std::string Material::*value;
};

constexpr std::array kTexts{
    TextColumn{"id", &Material::id},
    TextColumn{"name", &Material::name},
    TextColumn{"category", &Material::category},
    TextColumn{"designation", &Material::designation},
    TextColumn{"condition", &Material::condition},
    TextColumn{"appearance", &Material::appearance},
    TextColumn{"source", &Material::source},
    TextColumn{"note", &Material::note},
};

/// Files keep these units, which make short numbers: MPa, and millionths for the expansion.
double FileScale(const Property& property) {
    return property.value == &Material::expansion ? 1.0e6 : 1.0;
}

char Lower(char c) {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

std::string Lower(std::string_view text) {
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(), [](char c) { return Lower(c); });
    return out;
}

std::vector<std::string> Split(std::string_view text, char separator) {
    std::vector<std::string> out;
    while (!text.empty()) {
        const auto end = std::min(text.find(separator), text.size());
        if (end > 0) {
            out.emplace_back(text.substr(0, end));
        }
        text.remove_prefix(std::min(end + 1, text.size()));
    }
    return out;
}

/// Not from_chars, which has no decimal numbers on some systems.
std::optional<double> ToNumber(const std::string& text) {
    std::istringstream in(text);
    in.imbue(std::locale::classic());
    double value = 0.0;
    if (!(in >> value) || !(in >> std::ws).eof() || !std::isfinite(value)) {
        return std::nullopt;
    }
    return value;
}

std::string ToText(double value) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out.precision(12);
    out << value;
    return out.str();
}

using Row = std::vector<std::string>;

/// Fields in quotes can contain commas, line ends and doubled quotes.
std::vector<Row> ReadRows(std::string_view text) {
    std::vector<Row> rows;
    Row row;
    std::string field;
    bool quoted = false;
    const auto endRow = [&]() {
        row.push_back(std::exchange(field, {}));
        if (row.size() > 1 || !row.front().empty()) {
            rows.push_back(std::move(row));
        }
        row.clear();
    };
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (quoted) {
            if (c != '"') {
                field += c;
            } else if (i + 1 < text.size() && text[i + 1] == '"') {
                field += c;
                ++i;
            } else {
                quoted = false;
            }
        } else if (c == '"') {
            quoted = true;
        } else if (c == ',') {
            row.push_back(std::exchange(field, {}));
        } else if (c == '\n') {
            endRow();
        } else if (c != '\r') {
            field += c;
        }
    }
    endRow();
    return rows;
}

std::string Quoted(const std::string& field) {
    if (field.find_first_of(",\"\r\n") == std::string::npos) {
        return field;
    }
    std::string out = "\"";
    for (const char c : field) {
        out += c;
        if (c == '"') {
            out += c;
        }
    }
    return out + '"';
}

/// Points such as "10000:350;1000000:200". Nothing when they do not describe a curve that falls.
std::vector<std::array<double, 2>> ToFatigue(const std::string& field) {
    std::vector<std::array<double, 2>> points;
    for (const auto& pair : Split(field, ';')) {
        const auto parts = Split(pair, ':');
        const auto cycles = parts.size() == 2 ? ToNumber(parts[0]) : std::nullopt;
        const auto stress = parts.size() == 2 ? ToNumber(parts[1]) : std::nullopt;
        if (!cycles || !stress || !(*cycles >= 1.0) || !(*stress > 0.0) || (!points.empty() && (*cycles <= points.back()[0] || *stress >= points.back()[1]))) {
            return {};
        }
        points.push_back({*cycles, *stress});
    }
    return points;
}

/// Fills one material from the fields of a row.
class RowReader {
public:
    explicit RowReader(const Row& header) {
        for (const auto& name : header) {
            setters_.push_back(SetterFor(name));
        }
    }

    [[nodiscard]] Material Read(const Row& row) const {
        Material m;
        for (std::size_t i = 0; i < std::min(row.size(), setters_.size()); ++i) {
            if (setters_[i] && !row[i].empty()) {
                setters_[i](m, row[i]);
            }
        }
        return m;
    }

private:
    using Setter = std::function<void(Material&, const std::string&)>;

    static Setter SetterFor(const std::string& name) {
        for (const auto& text : kTexts) {
            if (name == text.key) {
                return [value = text.value](Material& m, const std::string& field) { m.*value = field; };
            }
        }
        for (const auto& property : kProperties) {
            if (name == property.key) {
                return [value = property.value, scale = FileScale(property)](Material& m, const std::string& field) {
                    if (const auto number = ToNumber(field)) {
                        m.*value = *number / scale;
                    }
                };
            }
        }
        if (name == "density") {
            return [](Material& m, const std::string& field) { m.density = ToNumber(field).value_or(0.0); };
        }
        if (name == "aliases") {
            return [](Material& m, const std::string& field) { m.aliases = Split(field, ';'); };
        }
        if (name == "fatigue") {
            return [](Material& m, const std::string& field) { m.fatigue = ToFatigue(field); };
        }
        return {};
    }

    std::vector<Setter> setters_;
};

std::string Join(std::span<const std::string_view> lines) {
    std::string out;
    for (const auto line : lines) {
        out += line;
        out += '\n';
    }
    return out;
}

} // namespace

std::span<const Property> Properties() {
    return kProperties;
}

const std::vector<Material>& Library() {
    static const std::vector<Material> kLibrary = ReadCsv(Join(data::MaterialLines()));
    return kLibrary;
}

const std::vector<std::string>& Categories() {
    static const std::vector<std::string> kCategories = []() {
        std::vector<std::string> out;
        for (const auto& m : Library()) {
            if (out.empty() || out.back() != m.category) {
                out.push_back(m.category);
            }
        }
        return out;
    }();
    return kCategories;
}

const std::vector<Source>& Sources() {
    static const std::vector<Source> kSources = []() {
        std::vector<Source> out;
        for (auto& row : ReadRows(Join(data::SourceLines()))) {
            row.resize(4);
            out.push_back({row[0], row[1], row[2], row[3]});
        }
        out.erase(out.begin()); // The names of the columns
        return out;
    }();
    return kSources;
}

const Material* Find(std::string_view name) {
    static const std::unordered_map<std::string, const Material*> kByName = []() {
        std::unordered_map<std::string, const Material*> out;
        const auto& library = Library();
        for (const auto& m : library) {
            out.emplace(Lower(m.name), &m);
        }
        for (const auto& m : library) {
            out.emplace(Lower(m.id), &m);
            for (const auto& alias : m.aliases) {
                out.emplace(Lower(alias), &m);
            }
        }
        return out;
    }();
    const auto it = kByName.find(Lower(name));
    return it == kByName.end() ? nullptr : it->second;
}

bool Matches(const Material& material, std::string_view words) {
    std::string text = material.name + ' ' + material.category + ' ' + material.designation + ' ' + material.condition;
    for (const auto& alias : material.aliases) {
        text += ' ' + alias;
    }
    text = Lower(text);
    const auto wanted = Split(Lower(words), ' ');
    return std::all_of(wanted.begin(), wanted.end(), [&text](const std::string& word) { return text.find(word) != std::string::npos; });
}

std::string SourceText(const Material& material) {
    std::string out;
    for (const auto& key : Split(material.source, ' ')) {
        const auto& sources = Sources();
        const auto it = std::find_if(sources.begin(), sources.end(), [&key](const Source& s) { return s.key == key; });
        if (it == sources.end()) {
            return material.source;
        }
        out += (out.empty() ? "" : "; ") + it->title;
    }
    return out;
}

std::string Problem(const Material& material) {
    if (material.name.find_first_not_of(' ') == std::string::npos) {
        return "The material needs a name.";
    }
    if (!std::isfinite(material.density) || material.density <= 0.0) {
        return "The density must be more than zero.";
    }
    for (const auto& property : kProperties) {
        const auto& value = material.*property.value;
        if (!value) {
            continue;
        }
        const std::string label = property.label;
        if (!std::isfinite(*value)) {
            return label + " is not a number.";
        }
        if (property.value == &Material::poissonRatio) {
            if (*value <= -1.0 || *value > 0.5) {
                return label + " must be between -1 and 0.5.";
            }
        } else if (property.value == &Material::meltingPoint) {
            if (*value < -constants::kZeroCelsius) {
                return label + " is below absolute zero.";
            }
        } else if (property.value != &Material::expansion && *value < 0.0) {
            return label + " cannot be less than zero."; // Some materials do shrink in the heat.
        } else if ((property.value == &Material::youngsModulus || property.value == &Material::shearModulus) && *value == 0.0) {
            return label + " must be more than zero.";
        }
    }
    return {};
}

std::string WriteCsv(std::span<const Material> materials) {
    std::string out;
    for (const auto& text : kTexts) {
        out += text.key;
        out += ',';
    }
    out += "density";
    for (const auto& property : kProperties) {
        out += ',';
        out += property.key;
    }
    out += ",aliases,fatigue\n";
    for (const auto& m : materials) {
        for (const auto& text : kTexts) {
            out += Quoted(m.*text.value) + ',';
        }
        out += ToText(m.density);
        for (const auto& property : kProperties) {
            const auto& value = m.*property.value;
            out += ',' + (value ? ToText(*value * FileScale(property)) : std::string());
        }
        std::string aliases;
        for (const auto& alias : m.aliases) {
            aliases += (aliases.empty() ? "" : ";") + alias;
        }
        std::string fatigue;
        for (const auto& [cycles, stress] : m.fatigue) {
            fatigue += (fatigue.empty() ? "" : ";") + ToText(cycles) + ':' + ToText(stress);
        }
        out += ',' + Quoted(aliases) + ',' + fatigue + '\n';
    }
    return out;
}

std::vector<Material> ReadCsv(std::string_view text) {
    std::vector<Material> out;
    const auto rows = ReadRows(text);
    if (rows.empty()) {
        return out;
    }
    const RowReader reader(rows.front());
    for (std::size_t i = 1; i < rows.size(); ++i) {
        if (auto material = reader.Read(rows[i]); Problem(material).empty()) {
            out.push_back(std::move(material));
        }
    }
    return out;
}

std::optional<Material> ReadCsv(std::string_view text, std::string_view name) {
    for (auto& material : ReadCsv(text)) {
        if (material.name == name) {
            return std::move(material);
        }
    }
    return std::nullopt;
}

} // namespace spark3d::materials
