#include "spark3d/bim/building_types.hpp"

#include "default_types.hpp"
#include "spark3d/bim/part_form.hpp"
#include "spark3d/bim/steel_sections.hpp"
#include "spark3d/materials/material_library.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <optional>
#include <set>
#include <unordered_set>
#include <utility>

namespace spark3d::bim {

namespace {

constexpr double kLeast = 0.001;

/// Stretches an outline around its middle until it has these outer sizes
void ResizeOutline(std::vector<std::vector<Vec3>>& outline, double sizeX, double sizeY) {
    Vec3 low = outline.front().front();
    Vec3 high = low;
    for (const auto& p : outline.front()) {
        low = {std::min(low.x, p.x), std::min(low.y, p.y), low.z};
        high = {std::max(high.x, p.x), std::max(high.y, p.y), high.z};
    }
    const Vec3 middle{(low.x + high.x) * 0.5, (low.y + high.y) * 0.5, 0.0};
    const double byX = sizeX / std::max(high.x - low.x, kLeast);
    const double byY = sizeY / std::max(high.y - low.y, kLeast);
    for (auto& loop : outline) {
        for (auto& p : loop) {
            p.x = middle.x + (p.x - middle.x) * byX;
            p.y = middle.y + (p.y - middle.y) * byY;
        }
    }
}

/// The form with the sizes of the type
PartForm Resized(PartForm form, const IfcFamilyType& type) {
    const double width = type.defaultWidthOrThicknessM;
    switch (type.category) {
    case IfcElementType::Wall:
        form.width = width;
        break;
    case IfcElementType::Slab:
        for (auto& loop : form.outline) {
            for (auto& p : loop) {
                p.z += form.height - width; // The upper side stays.
            }
        }
        form.height = width;
        break;
    case IfcElementType::Roof:
    case IfcElementType::Ceiling:
        form.height = width;
        break;
    case IfcElementType::Beam: // Its upper side stays too.
        SetSection(form, type.section, form.section.IsEmpty() ? 0.0 : form.turn, width, type.defaultHeightOrDepthM);
        break;
    case IfcElementType::Duct:
    case IfcElementType::Pipe:
        form.width = width;
        form.height = type.defaultHeightOrDepthM;
        break;
    default:
        if (!type.section.IsEmpty() || !form.section.IsEmpty()) {
            SetSection(form, type.section, form.section.IsEmpty() ? 0.0 : form.turn, width, type.defaultHeightOrDepthM);
        } else {
            ResizeOutline(form.outline, width, type.defaultHeightOrDepthM);
        }
        break;
    }
    return form;
}

Result<bool> ResizeOpening(IfcDocument& building, IfcElement part, const IfcFamilyType& type) {
    const auto wall = building.FindElement(part.hostGlobalId);
    const auto place = wall ? PlaceIn(*wall, part) : std::nullopt;
    if (!place) {
        return Result<bool>::Success(false); // It keeps the sizes that it came with.
    }
    const double offset = place->offset + (place->width - type.defaultWidthOrThicknessM) * 0.5;
    const auto put = PutInto(*wall, part, {offset, place->sill, type.defaultWidthOrThicknessM, type.defaultHeightOrDepthM});
    if (put) {
        building.UpdateElement(part);
    }
    return put;
}

Result<bool> Resize(IfcDocument& building, const IfcElement& part, const IfcFamilyType& type) {
    if (!HasTypeSizes(part.type)) {
        return Result<bool>::Success(false);
    }
    if (part.type == IfcElementType::Door || part.type == IfcElementType::Window) {
        return ResizeOpening(building, part, type);
    }
    auto form = FormOf(part);
    if (!form) {
        return Result<bool>::Success(false);
    }
    auto wanted = Resized(*form, type);
    return wanted == *form ? Result<bool>::Success(true) : ChangeForm(building, part.globalId, std::move(wanted));
}

/// Makes the parts ones of this type, one after the other
Result<bool> GiveType(IfcDocument& building, const std::vector<std::string>& ids, const IfcFamilyType& type, bool resizes) {
    using Answer = Result<bool>;
    for (const auto& id : ids) {
        auto part = building.FindElement(id);
        if (!part) {
            continue;
        }
        if (part->type != type.category) {
            return Answer::Failure(part->name + " is a part of another kind than this type.");
        }
        if (const auto sized = resizes ? Resize(building, *part, type) : Answer::Success(true); !sized) {
            return Answer::Failure(sized.error.starts_with(part->name) ? sized.error : part->name + ": " + sized.error);
        }
        part = building.FindElement(id);
        part->familyTypeId = type.typeId;
        building.UpdateElement(*part);
    }
    building.PropagateFamilyType(type.typeId);
    return Answer::Success(true);
}

} // namespace

bool HasLayers(IfcElementType type) noexcept {
    return type == IfcElementType::Wall || type == IfcElementType::Slab || type == IfcElementType::Roof || type == IfcElementType::Ceiling;
}

bool HasTypeSizes(IfcElementType type) noexcept {
    switch (type) {
    case IfcElementType::Space:
    case IfcElementType::Stair:
    case IfcElementType::Generic:
    case IfcElementType::Railing:
    case IfcElementType::Ramp:
    case IfcElementType::CurtainWall:
    case IfcElementType::Rebar:
        return false;
    default:
        return true;
    }
}

std::string MaterialOf(const std::vector<TypeLayer>& layers) {
    std::set<std::string> seen;
    std::string out;
    for (const auto& layer : layers) {
        if (!layer.material.empty() && seen.insert(layer.material).second) {
            out += (out.empty() ? "" : " + ") + layer.material;
        }
    }
    return out;
}

double ThicknessOf(const std::vector<TypeLayer>& layers) {
    double sum = 0.0;
    for (const auto& layer : layers) {
        sum += layer.thickness;
    }
    return std::round(sum * 1e9) / 1e9;
}

void SetLayers(IfcFamilyType& type, std::vector<TypeLayer> layers) {
    type.layers = std::move(layers);
    if (!type.layers.empty()) {
        type.materialName = MaterialOf(type.layers);
        type.defaultWidthOrThicknessM = ThicknessOf(type.layers);
    }
}

std::optional<double> ConductivityOf(const std::string& material) {
    if (const auto* known = materials::Find(material); known && known->conductivity.value_or(0.0) > 0.0) {
        return known->conductivity;
    }
    std::string words(material);
    std::transform(words.begin(), words.end(), words.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    // Also words of files from other countries. The first one that fits counts.
    using Usual = std::pair<const char*, const char*>;
    for (const auto& [word, usual] :
         {Usual{"insulat", "Mineral Wool"}, Usual{"isolat", "Mineral Wool"}, Usual{"wool", "Mineral Wool"}, Usual{"glaswol", "Glass Wool"}, Usual{"steinwol", "Mineral Wool"},
          Usual{"steenwol", "Mineral Wool"}, Usual{"mineralwol", "Mineral Wool"}, Usual{"gypsum", "Gypsum Board"}, Usual{"gips", "Gypsum Board"}, Usual{"plaster", "Gypsum Plaster"},
          Usual{"putz", "Gypsum Plaster"}, Usual{"brick", "Brick, Fired Clay"}, Usual{"baksteen", "Brick, Fired Clay"}, Usual{"ziegel", "Brick, Fired Clay"},
          Usual{"masonry", "Brick, Fired Clay"}, Usual{"mauerwerk", "Brick, Fired Clay"}, Usual{"metselwerk", "Brick, Fired Clay"}, Usual{"concrete", "Concrete C25/30"},
          Usual{"beton", "Concrete C25/30"}, Usual{"screed", "Concrete, Medium Density"}, Usual{"estrich", "Concrete, Medium Density"}, Usual{"dekvloer", "Concrete, Medium Density"},
          Usual{"wood", "Pine, Red"}, Usual{"timber", "Pine, Red"}, Usual{"holz", "Pine, Red"}, Usual{"hout", "Pine, Red"}, Usual{"tile", "Concrete Tile"},
          Usual{"steel", "Steel S235"}, Usual{"glass", "Glass, Soda Lime"}}) {
        if (const auto* known = words.find(word) == std::string::npos ? nullptr : materials::Find(usual); known && known->conductivity.value_or(0.0) > 0.0) {
            return known->conductivity;
        }
    }
    return std::nullopt;
}

double HeatResistanceOf(const std::vector<TypeLayer>& layers) {
    double sum = 0.0;
    for (const auto& layer : layers) {
        const auto conductivity = ConductivityOf(layer.material);
        if (layer.thickness <= 0.0) {
            continue;
        }
        if (!conductivity) {
            return 0.0;
        }
        sum += layer.thickness / *conductivity;
    }
    return sum;
}

std::string ProblemOf(const IfcFamilyType& type) {
    if (type.typeName.empty()) {
        return "The type needs a name.";
    }
    if (!type.layers.empty() && !HasLayers(type.category)) {
        return "Only walls, floors, roofs and ceilings have layers.";
    }
    for (const auto& layer : type.layers) {
        if (layer.material.empty()) {
            return "Each layer needs a material.";
        }
        if (!std::isfinite(layer.thickness) || layer.thickness < 0.0) {
            return "A layer cannot be thinner than 0.";
        }
    }
    const bool isTooSmall = type.defaultWidthOrThicknessM < kLeast || (!HasLayers(type.category) && type.defaultHeightOrDepthM < kLeast);
    return HasTypeSizes(type.category) && isTooSmall ? "The type has to be thicker than 1 mm." : std::string();
}

std::string NewTypeId(const IfcDocument& building) {
    for (std::size_t i = building.FamilyTypes().size() + 1;; ++i) {
        if (std::string id = "TYPE_" + std::to_string(i); !building.FindFamilyType(id)) {
            return id;
        }
    }
}

int PartsOfType(const IfcDocument& building, std::string_view typeId) {
    const auto& parts = building.Elements();
    return static_cast<int>(std::count_if(parts.begin(), parts.end(), [&](const IfcElement& each) { return each.familyTypeId == typeId; }));
}

Result<bool> ApplyType(IfcDocument& building, const std::vector<std::string>& ids, const std::string& typeId) {
    const auto type = building.FindFamilyType(typeId);
    if (!type) {
        return Result<bool>::Failure("This type is no longer in the building.");
    }
    IfcDocument trial = building;
    auto done = GiveType(trial, ids, *type, true);
    if (done) {
        building = std::move(trial);
    }
    return done;
}

Result<bool> StoreType(IfcDocument& building, const IfcFamilyType& wanted) {
    IfcFamilyType type = wanted;
    if (const auto size = SizeOf(type.section); std::abs(size[0] - type.defaultWidthOrThicknessM) > 1e-6 || std::abs(size[1] - type.defaultHeightOrDepthM) > 1e-6) {
        type.section = {}; // Other sizes make a plain rectangle of it.
    }
    if (const std::string problem = ProblemOf(type); !problem.empty()) {
        return Result<bool>::Failure(problem);
    }
    const auto old = building.FindFamilyType(type.typeId);
    if (!old) {
        building.AddFamilyType(type);
        return Result<bool>::Success(true);
    }
    if (old->category != type.category) {
        return Result<bool>::Failure("A type cannot become one of another kind.");
    }
    std::vector<std::string> ids;
    for (const auto& each : building.Elements()) {
        if (each.familyTypeId == type.typeId && each.type == type.category) {
            ids.push_back(each.globalId);
        }
    }
    // A part whose sizes were changed by hand keeps them while those of the type stay as they are.
    const bool resizes = old->defaultWidthOrThicknessM != type.defaultWidthOrThicknessM || (!HasLayers(type.category) && old->defaultHeightOrDepthM != type.defaultHeightOrDepthM) || old->section != type.section;
    IfcDocument trial = building;
    trial.UpdateFamilyType(type, false);
    auto done = GiveType(trial, ids, type, resizes);
    if (done) {
        building = std::move(trial);
    }
    return done;
}

namespace {

/// Its width or thickness, and its height or depth, as types name them. Nothing when it has no such sizes.
std::optional<std::pair<double, double>> SizesOf(const IfcElement& part) {
    const auto form = HasTypeSizes(part.type) ? FormOf(part) : std::nullopt;
    if (!form) {
        return std::nullopt;
    }
    if (HasLayers(part.type) && part.type != IfcElementType::Wall) {
        return std::pair{form->height, form->height};
    }
    if (!form->section.IsEmpty()) {
        const auto size = SizeOf(form->section);
        return std::pair{size[0], size[1]};
    }
    if (!form->line.empty()) {
        const bool isOpening = part.type == IfcElementType::Door || part.type == IfcElementType::Window;
        const double length = std::hypot(form->line.back().x - form->line.front().x, form->line.back().y - form->line.front().y);
        return std::pair{isOpening ? length : form->width, form->height};
    }
    return std::pair{part.bounds.SizeX(), part.bounds.SizeY()};
}

} // namespace

void FitTypes(IfcDocument& building, const std::vector<std::string>& ids) {
    constexpr double kNear = 5e-4;
    for (const auto& id : ids) {
        auto part = building.FindElement(id);
        const auto type = part ? building.FindFamilyType(part->familyTypeId) : std::nullopt;
        const auto sizes = type ? SizesOf(*part) : std::nullopt;
        if (!sizes) {
            continue;
        }
        const SteelSection section = part->form ? part->form->section : SteelSection{};
        const bool fits = section == type->section && std::abs(sizes->first - type->defaultWidthOrThicknessM) < kNear &&
                          (HasLayers(part->type) || std::abs(sizes->second - type->defaultHeightOrDepthM) < kNear) && part->materialName == type->materialName;
        if (fits) {
            continue;
        }
        part->familyTypeId = TypeFor(building, part->type, part->materialName, sizes->first, sizes->second, section);
        const auto own = *building.FindFamilyType(part->familyTypeId);
        part->properties["Family"] = own.familyName;
        part->properties["TypeName"] = own.typeName;
        building.UpdateElement(*part);
    }
}

Result<bool> GiveSection(IfcDocument& building, const std::vector<std::string>& ids, const SteelSection& section, double turn) {
    using Answer = Result<bool>;
    if (!section.IsEmpty() && !ProblemOf(section).empty()) {
        return Answer::Failure(ProblemOf(section));
    }
    IfcDocument trial = building;
    for (const auto& id : ids) {
        const auto part = trial.FindElement(id);
        auto form = part && (part->type == IfcElementType::Beam || part->type == IfcElementType::Column) ? FormOf(*part) : std::nullopt;
        if (!form) {
            return Answer::Failure((part ? part->name : id) + " is no beam or column that can have a section.");
        }
        const auto size = section.IsEmpty() ? SizeOf(form->section) : SizeOf(section);
        if (section.IsEmpty() && form->section.IsEmpty()) {
            continue;
        }
        SetSection(*form, section, turn, size[0], size[1]);
        if (const auto done = ChangeForm(trial, id, std::move(*form)); !done) {
            return done;
        }
    }
    FitTypes(trial, ids);
    building = std::move(trial);
    return Answer::Success(true);
}

Result<bool> RemoveType(IfcDocument& building, const std::string& typeId) {
    if (const int parts = PartsOfType(building, typeId); parts > 0) {
        return Result<bool>::Failure("The building has " + std::to_string(parts) + (parts == 1 ? " part" : " parts") + " of this type.");
    }
    return building.RemoveFamilyType(typeId) ? Result<bool>::Success(true) : Result<bool>::Failure("This type is no longer in the building.");
}

} // namespace spark3d::bim
