#include "spark3d/bim/heat_loss.hpp"

#include "part_rays.hpp"

#include "spark3d/bim/equipment.hpp"
#include "spark3d/bim/plain_text.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <unordered_map>
#include <utility>

namespace spark3d::bim {

namespace {

/// The area of all floors on the ground, and the length of their edges to the outside
struct GroundPlan {
    double area = 0.0;
    double edge = 0.0;
};
GroundPlan GroundPlanOf(const Envelopes& envelopes) {
    GroundPlan out;
    for (const auto& room : envelopes.rooms) {
        double onGround = 0.0;
        for (const auto& face : room.faces) {
            onGround += face.side == EnvelopeFace::Side::Floor && face.behind == Behind::Ground ? face.area : 0.0;
        }
        out.area += onGround;
        for (const auto& face : room.faces) {
            if (onGround > 0.0 && face.side == EnvelopeFace::Side::Wall && face.behind != Behind::Room) {
                const auto& line = face.outline.front();
                out.edge += std::hypot(line[1].x - line[0].x, line[1].y - line[0].y) + std::hypot(line[2].x - line[1].x, line[2].y - line[1].y);
            }
        }
    }
    return out;
}

} // namespace

double RoomTemperatureOf(const IfcElement& room, double usual) {
    const auto own = room.properties.find(kRoomTemperature);
    const double value = own == room.properties.end() ? usual : NumberOr(own->second, usual);
    return value > -50.0 && value < 100.0 ? value : usual;
}

double GroundFloorU(double area, double edge, double wallThickness, double resistance) {
    constexpr double kSoil = 2.0; // W/(m K), sand or gravel
    if (!(area > 0.0)) {
        return 0.0;
    }
    if (!(edge > 0.0)) { // No side is outside.
        return 1.0 / (resistance + 0.21);
    }
    const double size = area / (0.5 * edge);
    const double thick = wallThickness + kSoil * (0.17 + resistance + 0.04);
    return thick < size ? 2.0 * kSoil / (std::numbers::pi * size + thick) * std::log(std::numbers::pi * size / thick + 1.0) : kSoil / (0.457 * size + thick);
}

std::vector<RoomHeat> HeatLossOf(const IfcDocument& building, const Envelopes& envelopes, const HeatRules& rules) {
    std::unordered_map<std::string, double> temperatures;
    for (const auto& part : building.Elements()) {
        if (part.type == IfcElementType::Space) {
            temperatures[part.globalId] = RoomTemperatureOf(part, rules.inside);
        }
    }
    const auto ground = GroundPlanOf(envelopes);
    std::vector<RoomHeat> out;
    for (const auto& room : envelopes.rooms) {
        RoomHeat heat{room.id, room.name, room.area, temperatures[room.id], 0.0, 0.0, 0.0, 0.0, 0.0, 0.0};
        for (const auto& face : room.faces) {
            const double other = face.behind == Behind::Outside ? rules.outside : face.behind == Behind::Ground ? rules.yearly : temperatures[face.room];
            const double drop = heat.temperature - other;
            for (const auto& patch : face.patches) {
                double u = patch.u + (face.behind == Behind::Outside ? rules.bridges : 0.0);
                if (face.behind == Behind::Ground && face.side == EnvelopeFace::Side::Floor) {
                    constexpr double kWall = 0.3;    // Meters. It counts for little.
                    constexpr double kYearly = 1.45; // EN 12831, because the ground is not always as warm as on average
                    u = kYearly * GroundFloorU(ground.area, ground.edge, kWall, std::max(0.0, 1.0 / patch.u - 0.17));
                }
                const bool isFilling = patch.kind == IfcElementType::Door || patch.kind == IfcElementType::Window || patch.kind == IfcElementType::CurtainWall;
                auto& sum = isFilling ? heat.windows : face.side == EnvelopeFace::Side::Wall ? heat.walls : face.side == EnvelopeFace::Side::Floor ? heat.floor : heat.roof;
                sum += patch.area * u * drop;
            }
        }
        heat.air = 0.34 * rules.airChanges * room.volume * (heat.temperature - rules.outside); // 0.34 Wh/(m3 K) warm the air.
        const auto space = building.FindElement(room.id);
        if (space) {
            const RoomSpace inside(*space);
            for (const auto& part : building.Elements()) {
                const auto* kind = EquipmentKindOf(part);
                heat.planned += kind && !kind->isSource && kind->service == Service::Heat && inside.Has(part.bounds.Center()) ? HeatOf(part) : 0.0;
            }
        }
        out.push_back(std::move(heat));
    }
    return out;
}

} // namespace spark3d::bim
