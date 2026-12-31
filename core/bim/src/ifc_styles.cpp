#include "ifc_styles.hpp"

#include <algorithm>
#include <cmath>

namespace spark3d::bim {

namespace {

constexpr int kDeepest = 6; // Styles in styles

std::uint8_t Shade(double value) {
    return static_cast<std::uint8_t>(std::lround(255.0 * std::clamp(value, 0.0, 1.0)));
}

double NumberAt(const std::vector<StepValue>& values, std::size_t at, double instead) {
    return at < values.size() && values[at].IsNumber() ? values[at].number : instead;
}

int IdAt(const std::vector<StepValue>& values, std::size_t at) {
    return at < values.size() ? values[at].id : 0;
}

} // namespace

std::optional<PartColor> IfcStyles::FaceColors::Of(std::size_t face) const {
    const int at = face < faces.size() ? faces[face] : 0;
    return at >= 1 && static_cast<std::size_t>(at) <= colors.size() ? std::optional(colors[static_cast<std::size_t>(at) - 1]) : std::nullopt;
}

IfcStyles::IfcStyles(const StepFile& step) : step_(step) {
    for (const int id : step.Ids()) {
        const auto type = step.TypeOf(id);
        if (type == "IFCSTYLEDITEM") { // Item, Styles, Name
            if (const int shape = step.ValueOf(id, 0).id; shape != 0) {
                if (const auto color = StyleColor(id, 0)) {
                    shapes_.emplace(shape, *color);
                }
            }
        } else if (type == "IFCINDEXEDCOLOURMAP") {
            ReadMap(id);
        } else if (type == "IFCMATERIALDEFINITIONREPRESENTATION") {
            ReadMaterial(id);
        }
    }
}

PartColor IfcStyles::ColorAt(const std::vector<StepValue>& numbers, double transparency) const {
    return {Shade(NumberAt(numbers, 0, 0.8)), Shade(NumberAt(numbers, 1, 0.8)), Shade(NumberAt(numbers, 2, 0.8)), Shade(1.0 - transparency)};
}

/// Goes through the styles down to the one with a color for surfaces.
std::optional<PartColor> IfcStyles::StyleColor(int id, int depth) const {
    const auto type = step_.TypeOf(id);
    const auto values = step_.ValuesOf(id);
    if (type == "IFCSURFACESTYLERENDERING" || type == "IFCSURFACESTYLESHADING") { // Color, Transparency
        auto color = step_.ValuesOf(IdAt(values, 0));                              // Name, Red, Green, Blue
        if (color.size() < 4) {
            return std::nullopt;
        }
        color.erase(color.begin());
        return ColorAt(color, NumberAt(values, 1, 0.0));
    }
    const std::size_t list = type == "IFCSTYLEDITEM" ? 1 : type == "IFCPRESENTATIONSTYLEASSIGNMENT" ? 0 : type == "IFCSURFACESTYLE" ? 2 : values.size();
    if (depth >= kDeepest || list >= values.size()) {
        return std::nullopt;
    }
    for (const auto& style : values[list].items) {
        if (const auto color = StyleColor(style.id, depth + 1)) {
            return color;
        }
    }
    return std::nullopt;
}

void IfcStyles::ReadMaterial(int id) {
    const auto values = step_.ValuesOf(id); // Name, Description, Representations, Material
    const std::string name = step_.ValueOf(IdAt(values, 3), 0).text;
    if (values.size() < 4 || name.empty()) {
        return;
    }
    for (const auto& representation : values[2].items) {
        for (const auto& item : step_.ValueOf(representation.id, 3).items) {
            if (const auto color = step_.TypeOf(item.id) == "IFCSTYLEDITEM" ? StyleColor(item.id, 0) : std::nullopt) {
                materials_.emplace(name, *color);
                return;
            }
        }
    }
}

void IfcStyles::ReadMap(int id) {
    const auto values = step_.ValuesOf(id); // Faces, Opacity, Colors, Index
    if (values.size() < 4) {
        return;
    }
    auto& made = faces_[values[0].id];
    made = {};
    for (const auto& color : step_.ValueOf(values[2].id, 0).items) {
        made.colors.push_back(ColorAt(color.items, 1.0 - NumberAt(values, 1, 1.0)));
    }
    for (const auto& face : values[3].items) {
        const bool isGood = face.number >= 1.0 && face.number <= static_cast<double>(made.colors.size());
        made.faces.push_back(isGood ? static_cast<int>(face.number) : 0);
    }
}

std::optional<PartColor> IfcStyles::OfShape(int id) const {
    const auto found = shapes_.find(id);
    return found == shapes_.end() ? std::nullopt : std::optional(found->second);
}

std::optional<PartColor> IfcStyles::OfMaterial(const std::string& name) const {
    const auto found = materials_.find(name);
    return found == materials_.end() ? std::nullopt : std::optional(found->second);
}

const IfcStyles::FaceColors* IfcStyles::OfFaces(int id) const {
    const auto found = faces_.find(id);
    return found == faces_.end() ? nullptr : &found->second;
}

} // namespace spark3d::bim
