#include "detail_parts.hpp"
#include "run_joints.hpp"

#include "spark3d/bim/element_shape.hpp"
#include "spark3d/bim/part_form.hpp"
#include "spark3d/bim/plain_text.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <numbers>
#include <sstream>
#include <unordered_map>
#include <utility>

namespace spark3d::bim {

namespace {

bool HasRecipe(const IfcElement& part) {
    return std::any_of(part.properties.begin(), part.properties.end(),
                       [](const auto& each) { return each.first == kReinforcement || each.first == kJointStart || each.first == kJointEnd || each.first == kJointFoot; });
}

std::vector<IfcElement> WantedFor(const IfcElement& part) {
    std::vector<IfcElement> out;
    if (const auto bars = TakesReinforcement(part) ? ReinforcementOf(part) : std::nullopt) {
        out = BarsOf(part, *bars);
    }
    for (const auto place : {JointPlace::Start, JointPlace::End, JointPlace::Foot}) {
        if (const auto joint = JointOf(part, place)) {
            auto parts = JointParts(part, place, *joint);
            std::move(parts.begin(), parts.end(), std::back_inserter(out));
        }
    }
    return out;
}

bool IsNear(const Vec3& a, const Vec3& b) {
    return std::abs(a.x - b.x) < 1e-7 && std::abs(a.y - b.y) < 1e-7 && std::abs(a.z - b.z) < 1e-7;
}

/// The same thing at the same place, whatever its ID and its name
bool IsSame(const IfcElement& a, const IfcElement& b) {
    if (a.type != b.type || a.ifcClass != b.ifcClass || a.levelGlobalId != b.levelGlobalId || a.phase != b.phase || !IsNear(a.bounds.min, b.bounds.min) || !IsNear(a.bounds.max, b.bounds.max)) {
        return false;
    }
    if (a.form.has_value() != b.form.has_value() || (a.shape == nullptr) != (b.shape == nullptr) || (a.shape && a.shape->triangles.size() != b.shape->triangles.size())) {
        return false;
    }
    return !a.form || (std::abs(a.form->width - b.form->width) < 1e-7 && std::equal(a.form->line.begin(), a.form->line.end(), b.form->line.begin(), b.form->line.end(), IsNear));
}

} // namespace

std::map<std::string, double> ValuesFrom(std::string_view text) {
    std::map<std::string, double> out;
    std::istringstream in{std::string(text)};
    for (std::string word; in >> word && out.size() < 20;) {
        const auto equals = word.find('=');
        double value = 0.0;
        if (equals != std::string::npos && ReadNumber(word.data() + equals + 1, word.data() + word.size(), value) && std::isfinite(value)) {
            out[word.substr(0, equals)] = value;
        }
    }
    return out;
}

std::optional<StraightPart> StraightOf(const IfcElement& part, bool anySection) {
    const auto form = FormOf(part);
    if (!form || (!anySection && !form->section.IsEmpty())) {
        return std::nullopt;
    }
    if (form->line.size() == 2) {
        StraightPart out{FrameOf(*form), form->width, form->height};
        if (!form->section.IsEmpty()) {
            const auto size = SizeOf(form->section);
            out.width = size[0];
            out.height = size[1];
        }
        return out;
    }
    if (part.type != IfcElementType::Column || form->outline.empty() || (!anySection && form->outline.size() > 1)) {
        return std::nullopt;
    }
    // Along the first side of its section when that is a rectangle, and else as the section is turned
    const auto& edge = form->outline.front();
    const Vec3 middle = part.bounds.Center();
    Vec3 side{1.0, 0.0, 0.0};
    double width = part.bounds.SizeX();
    double height = part.bounds.SizeY();
    if (form->section.IsEmpty() && edge.size() == 4) {
        const auto way = [&](std::size_t i) { return Vec3{edge[(i + 1) % 4].x - edge[i].x, edge[(i + 1) % 4].y - edge[i].y, 0.0}; };
        const Vec3 u = way(0);
        const Vec3 v = way(1);
        width = std::hypot(u.x, u.y);
        height = std::hypot(v.x, v.y);
        if (std::abs(u.x * v.x + u.y * v.y) > 1e-4 * width * height || !IsNear(Vec3{u.x + way(2).x, u.y + way(2).y, 0.0}, {})) {
            return std::nullopt;
        }
        side = {u.x / width, u.y / width, 0.0};
    } else if (!form->section.IsEmpty()) {
        const double angle = form->turn * std::numbers::pi / 180.0;
        side = {std::cos(angle), std::sin(angle), 0.0};
        const auto size = SizeOf(form->section);
        width = size[0];
        height = size[1];
    } else if (!anySection) {
        return std::nullopt;
    }
    return StraightPart{{{middle.x, middle.y, part.bounds.min.z}, {0.0, 0.0, 1.0}, side, {-side.y, side.x, 0.0}, part.bounds.SizeZ()}, width, height};
}

IfcElement DetailOf(const IfcElement& part, IfcElementType type, const char* kind, std::string name, const std::string& material) {
    IfcElement out;
    out.name = std::move(name);
    out.type = type;
    out.discipline = IfcDiscipline::Structure;
    out.levelGlobalId = part.levelGlobalId;
    out.hostGlobalId = part.globalId;
    out.materialName = material;
    out.phase = part.phase;
    out.properties[kDetail] = kind;
    return out;
}

bool IsDetail(const IfcElement& part) {
    return part.properties.contains(kDetail);
}

void UpdateDetails(IfcDocument& building) {
    auto& parts = building.EditElements();
    auto fittings = FittingsOf(parts, true).parts;
    std::unordered_map<std::string, std::vector<std::size_t>> there; // By the part that they belong to
    std::vector<std::size_t> hosts;
    for (std::size_t i = 0; i < parts.size(); ++i) {
        if (IsDetail(parts[i])) {
            there[parts[i].hostGlobalId].push_back(i);
        } else if (HasRecipe(parts[i]) || fittings.contains(parts[i].globalId)) {
            hosts.push_back(i);
        }
    }
    if (there.empty() && hosts.empty()) {
        return;
    }
    std::vector<bool> isKept(parts.size(), true);
    std::vector<IfcElement> added;
    const auto drop = [&](const std::vector<std::size_t>& old) {
        for (const std::size_t i : old) {
            isKept[i] = false;
        }
    };
    for (const std::size_t host : hosts) {
        auto wanted = WantedFor(parts[host]);
        if (const auto own = fittings.find(parts[host].globalId); own != fittings.end()) {
            std::move(own->second.begin(), own->second.end(), std::back_inserter(wanted));
        }
        const auto old = there.extract(parts[host].globalId);
        const auto places = old.empty() ? std::vector<std::size_t>{} : old.mapped();
        const bool isSame = std::equal(places.begin(), places.end(), wanted.begin(), wanted.end(), [&](std::size_t i, const IfcElement& each) { return IsSame(parts[i], each); });
        if (isSame) {
            continue;
        }
        drop(places);
        for (std::size_t i = 0; i < wanted.size(); ++i) {
            wanted[i].globalId = parts[host].globalId + "_D" + std::to_string(i + 1);
            added.push_back(std::move(wanted[i]));
        }
    }
    for (const auto& [host, places] : there) { // What they belonged to is gone, or has none any more.
        drop(places);
    }
    std::size_t next = 0;
    for (std::size_t i = 0; i < parts.size(); ++i) {
        if (isKept[i]) {
            if (next != i) {
                parts[next] = std::move(parts[i]);
            }
            ++next;
        }
    }
    parts.resize(next);
    std::move(added.begin(), added.end(), std::back_inserter(parts));
}

} // namespace spark3d::bim
