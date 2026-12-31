#include "building_picture.hpp"

#include "spark3d/bim/element_shape.hpp"
#include "spark3d/bim/scene_model.hpp"

#include <algorithm>
#include <cmath>
#include <string_view>
#include <unordered_set>
#include <utility>

namespace spark3d::ui::desktop {

using bim::IfcElementType;

namespace {

constexpr float kMm = 1000.0F; // In a meter

bool FillsOpening(IfcElementType type) {
    return type == IfcElementType::Door || type == IfcElementType::Window;
}

/// The sides of a door or a window would lie in the sides of its opening. A gap keeps them from flickering.
void MakeSmaller(bim::RenderMeshNode& node, bool isBox) {
    constexpr double kGap = 0.001;
    constexpr double kScale = 0.998; // The bounds say nothing about the sides of a slanted one.
    const auto smaller = [isBox](double at, double low, double high) {
        const double middle = (low + high) / 2.0;
        return !isBox ? middle + kScale * (at - middle) : high - low > 4.0 * kGap ? std::clamp(at, low + kGap, high - kGap) : at;
    };
    const auto& box = node.clippedBounds;
    for (auto& vertex : node.vertices) {
        auto& p = vertex.position;
        p = {smaller(p.x, box.min.x, box.max.x), smaller(p.y, box.min.y, box.max.y), smaller(p.z, box.min.z, box.max.z)};
    }
}

viewport::ColoredPart PartOf(const bim::RenderMeshNode& node) {
    viewport::ColoredPart part;
    part.id = node.globalId;
    const auto shade = [](float value) { return static_cast<std::uint8_t>(std::lround(255.0F * std::clamp(value, 0.0F, 1.0F))); };
    part.color = {shade(node.color.r), shade(node.color.g), shade(node.color.b)};
    part.opacity = node.color.a;
    part.points.reserve(node.vertices.size());
    for (const auto& vertex : node.vertices) {
        const auto& p = vertex.position;
        part.points.push_back({static_cast<float>(p.x) * kMm, static_cast<float>(p.y) * kMm, static_cast<float>(p.z) * kMm});
    }
    for (std::size_t i = 0; i + 2 < node.indices.size(); i += 3) {
        part.triangles.push_back({node.indices[i], node.indices[i + 1], node.indices[i + 2]});
    }
    return part;
}

} // namespace

std::shared_ptr<const viewport::ColoredPartList> BuildingPicture::Draw(const bim::IfcDocument& building, const Filter& filter) {
    const auto isShown = [&](const bim::IfcElement& part) {
        return !filter.hiddenLevels.contains(part.levelGlobalId) && !filter.hiddenTrades.contains(part.discipline);
    };
    std::unordered_set<std::string_view> hidden;
    std::unordered_map<std::string_view, std::vector<bim::Aabb3>> openings;
    for (const auto& part : building.Elements()) {
        if (!isShown(part)) {
            hidden.insert(part.globalId);
        }
        if (FillsOpening(part.type) && !part.hostGlobalId.empty()) {
            openings[part.hostGlobalId].push_back(part.bounds);
        }
    }
    std::unordered_set<std::string> colliding;
    for (const auto& [first, second] : filter.collisions) {
        if (!hidden.contains(first) && !hidden.contains(second)) {
            colliding.insert(first);
            colliding.insert(second);
        }
    }

    viewport::ColoredPartList out;
    out.reserve(building.Elements().size());
    std::unordered_map<std::string, Known> known;
    known.reserve(building.Elements().size());
    for (const auto& part : building.Elements()) {
        if (hidden.contains(part.globalId) || part.bounds.Volume() <= 0.0) {
            continue;
        }
        Look look{part.bounds, part.shape, part.type, part.discipline, part.phase, colliding.contains(part.globalId), part.color, {}, false, {}};
        if (filter.colors) {
            const auto color = filter.colors->find(part.globalId);
            look.isPale = color == filter.colors->end();
            look.compared = look.isPale ? std::nullopt : std::optional(color->second);
        }
        if (const auto own = openings.find(part.globalId); own != openings.end()) {
            look.openings = own->second;
        }
        if (const auto before = known_.find(part.globalId); before != known_.end() && before->second.look == look) {
            out.push_back(before->second.part);
        } else {
            auto node = bim::NodeOf(part, look.openings, look.collides);
            if (look.isPale) {
                node.color = {0.75F, 0.77F, 0.80F, 0.25F};
            } else if (look.compared) {
                const auto share = [](std::uint8_t value) { return static_cast<float>(value) / 255.0F; };
                node.color = {share(look.compared->red), share(look.compared->green), share(look.compared->blue), share(look.compared->opacity)};
            }
            if (FillsOpening(part.type)) {
                MakeSmaller(node, bim::IsPlainBox(part));
            }
            if (node.indices.empty()) {
                continue;
            }
            out.push_back(std::make_shared<const viewport::ColoredPart>(PartOf(node)));
        }
        known.insert_or_assign(part.globalId, Known{std::move(look), out.back()});
    }
    known_ = std::move(known);
    return std::make_shared<const viewport::ColoredPartList>(std::move(out));
}

} // namespace spark3d::ui::desktop
