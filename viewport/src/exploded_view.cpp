#include "spark3d/viewport/exploded_view.hpp"

#include "spark3d/assembly/explode.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/fastener_stack.hpp"
#include "spark3d/document/feature_params.hpp"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <set>

namespace spark3d::viewport {

namespace {

std::set<std::string> WeldBodies(const std::vector<document::FeatureNode>& features) {
    std::set<std::string> welds;
    for (const auto& feature : features) {
        if (feature.type == document::FeatureType::Weld) {
            welds.insert(feature.outputBodyId);
        }
    }
    return welds;
}

} // namespace

bool HasPartsToExplode(const document::ICommandSession& session) {
    const auto welds = WeldBodies(session.ListFeatures());
    const auto bodies = session.ListBodies();
    return std::count_if(bodies.begin(), bodies.end(), [&](const auto& body) { return !welds.contains(body.id); }) > 1;
}

std::vector<BodyShift> ExplodedShifts(const document::ICommandSession& session, double spacing,
                                      const std::map<std::string, kernel::Vec3>& moved) {
    const auto features = session.ListFeatures();
    const auto welds = WeldBodies(features);
    auto bodies = session.ListBodies();
    std::erase_if(bodies, [&](const auto& body) { return welds.contains(body.id); });
    if (bodies.size() < 2) {
        return {};
    }
    const auto state = session.GetAssemblyState();
    const auto fasteners = document::FastenersOf(session);
    std::vector<assembly::ExplodedPart> parts;
    kernel::BoundingBox all = bodies.front().bounds;
    bool hasBase = false;
    for (const auto& body : bodies) {
        const auto& b = body.bounds;
        all.min = {std::min(all.min.x, b.min.x), std::min(all.min.y, b.min.y), std::min(all.min.z, b.min.z)};
        all.max = {std::max(all.max.x, b.max.x), std::max(all.max.y, b.max.y), std::max(all.max.z, b.max.z)};
        assembly::ExplodedPart part{b, false, std::nullopt};
        if (const auto placed = document::ComponentOfBody(features, body.id); placed.component) {
            const auto grounded = placed.component->parameters.find(document::param::kGrounded);
            // Only one part stays, so that all others come apart.
            part.base = !hasBase && !placed.pattern && grounded != placed.component->parameters.end() && grounded->second != 0.0;
            hasBase = hasBase || part.base;
            if (const auto axis = state.axes.find(placed.component->id); axis != state.axes.end()) {
                part.axis = axis->second;
            }
        }
        if (const auto fastener = fasteners.find(body.id); fastener != fasteners.end()) {
            part.axis = fastener->second.out;
            part.role = fastener->second.group == generators::LibraryGroup::Bolts ? assembly::ExplodedPart::Role::Screw : assembly::ExplodedPart::Role::OnScrew;
        }
        parts.push_back(part);
    }
    const double size = std::max({all.SizeX(), all.SizeY(), all.SizeZ()});
    const auto apart = assembly::Explode(parts, 0.15 * size * spacing / 100.0);
    const auto shiftOf = [](const std::string& body, const kernel::Vec3& by) { return BodyShift{body, {by, {0.0, 0.0, 1.0}, {1.0, 0.0, 0.0}}}; };
    std::vector<BodyShift> shifts;
    bool isApart = false;
    for (std::size_t i = 0; i < bodies.size(); ++i) {
        auto by = apart[i];
        if (const auto hand = moved.find(bodies[i].id); hand != moved.end()) {
            by = {by.x + hand->second.x, by.y + hand->second.y, by.z + hand->second.z};
        }
        isApart = isApart || by.x != 0.0 || by.y != 0.0 || by.z != 0.0;
        shifts.push_back(shiftOf(bodies[i].id, by));
    }
    for (const auto& weld : welds) {
        shifts.push_back(shiftOf(weld, {}));
        shifts.back().hidden = isApart;
    }
    for (auto& shift : shifts) {
        shift.exploded = isApart;
    }
    return shifts;
}

} // namespace spark3d::viewport
