#include "spark3d/bim/room_light.hpp"

#include "part_rays.hpp"

#include "spark3d/bim/building_types.hpp"
#include "spark3d/bim/element_shape.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <future>
#include <numbers>
#include <thread>
#include <unordered_map>
#include <utility>

namespace spark3d::bim {

namespace {

constexpr double kFar = 500.0;       // Meters
constexpr double kTable = 0.85;      // The height where light is needed
constexpr double kLightThrough = 0.6; // Two panes and their frame, when nothing else is known
constexpr double kSunThrough = 0.5;

bool IsGlass(const IfcElement& part) {
    return part.type == IfcElementType::Window || part.type == IfcElementType::CurtainWall;
}

class Light {
public:
    explicit Light(const IfcDocument& building) : building_(building), rays_(building) {}

    /// What comes through the windows on this line from the open: 0 to 1, or nothing when a solid part is in the way
    struct Way {
        double through = 1.0;
        int panes = 0;
        bool isBlockedOutside = false; // Behind a window
    };
    [[nodiscard]] Way Look(const Vec3& from, const Vec3& way) const {
        Way out;
        for (const auto& each : rays_.Along(from, way, kFar)) {
            const auto& part = building_.Elements()[each.part];
            if (IsGlass(part)) {
                out.through *= GlassValue(building_, part, kLightTransmission, kLightThrough);
                ++out.panes;
                continue;
            }
            if (out.panes == 0) {
                out.through = 0.0;
            }
            out.isBlockedOutside = out.panes > 0;
            break;
        }
        return out;
    }

    [[nodiscard]] bool SeesSun(const Vec3& from, const Vec3& way, std::size_t without) const {
        const auto met = rays_.Along(from, way, kFar);
        return std::none_of(met.begin(), met.end(), [&](const auto& each) { return each.part != without && !IsGlass(building_.Elements()[each.part]); });
    }

private:
    const IfcDocument& building_;
    PartRays rays_;
};

/// From the sky and from what stands before the window, as a part of the light outside
double DirectShare(const Light& light, const Vec3& at, bool isFine) {
    const int heights = isFine ? 30 : 15;
    const int turns = isFine ? 120 : 60;
    constexpr double kBackFromOutside = 0.1; // Houses and trees are this bright beside the sky: BRE
    double sum = 0.0;
    double all = 0.0;
    for (int i = 0; i < heights; ++i) {
        const double height = (i + 0.5) * 0.5 * std::numbers::pi / heights;
        const double weight = (1.0 + 2.0 * std::sin(height)) / 3.0 * std::sin(height) * std::cos(height);
        for (int k = 0; k < turns; ++k) {
            const double turn = (k + 0.5) * 2.0 * std::numbers::pi / turns;
            const auto way = light.Look(at, {std::cos(height) * std::cos(turn), std::cos(height) * std::sin(turn), std::sin(height)});
            sum += way.panes > 0 ? weight * way.through * (way.isBlockedOutside ? kBackFromOutside : 1.0) : 0.0;
            all += weight;
        }
    }
    return sum / all;
}

/// Light that comes back from the walls, the floor and the ceiling: the split-flux formula of the BRE, with usual light colors
double IndirectShare(const IfcDocument& building, const RoomEnvelope& room) {
    constexpr double kBack = 0.5;       // On average
    constexpr double kLower = 0.35;     // Of the floor and the lower half of the walls
    constexpr double kUpper = 0.65;     // Of the ceiling and the upper half
    constexpr double kFreeSky = 39.0;   // When nothing stands before the windows
    double glass = 0.0;
    double around = 0.0;
    for (const auto& face : room.faces) {
        around += face.area;
        for (const auto& patch : face.patches) {
            if (face.behind == Behind::Outside && (patch.kind == IfcElementType::Window || patch.kind == IfcElementType::CurtainWall)) {
                const auto part = building.FindElement(patch.parts.front());
                glass += patch.area * (part ? GlassValue(building, *part, kLightTransmission, kLightThrough) : kLightThrough);
            }
        }
    }
    return around > 0.0 ? 0.01 * glass / (around * (1.0 - kBack)) * (kFreeSky * kLower + 5.0 * kUpper) : 0.0;
}

RoomLight LightOf(const IfcDocument& building, const Light& light, const RoomEnvelope& room) {
    RoomLight one{room.id, room.name, 0.0, 0.0, 0.0};
    const auto part = building.FindElement(room.id);
    const double indirect = IndirectShare(building, room);
    if (!part || indirect <= 0.0) { // Without windows of its own
        return one;
    }
    const RoomSpace space(*part);
    const double z = space.Bottom() + kTable;
    const auto at = [&](double x, double y, bool isFine) { return 100.0 * (DirectShare(light, {x, y, z}, isFine) + indirect); };
    const auto middle = part->bounds.Center();
    one.daylight = at(middle.x, middle.y, true);
    constexpr double kFromWalls = 0.5;
    constexpr int kMost = 5;
    std::vector<double> values;
    for (int i = 0; i < kMost * kMost; ++i) {
        const double x = part->bounds.min.x + kFromWalls + (part->bounds.SizeX() - 2.0 * kFromWalls) * (i / kMost) / (kMost - 1);
        const double y = part->bounds.min.y + kFromWalls + (part->bounds.SizeY() - 2.0 * kFromWalls) * (i % kMost) / (kMost - 1);
        if (part->bounds.SizeX() > 1.2 && part->bounds.SizeY() > 1.2 && space.HasBelow(x, y)) {
            values.push_back(at(x, y, false));
        }
    }
    if (values.empty()) {
        values.push_back(one.daylight);
    }
    one.least = *std::min_element(values.begin(), values.end());
    for (const double each : values) {
        one.average += each / static_cast<double>(values.size());
    }
    return one;
}

struct Clear { // W/m2 on a clear day
    double beam = 0.0;
    double sky = 0.0;
};
/// Meinel's formula for the beam, and a tenth of it from the sky
Clear ClearDay(double heightDegrees) {
    if (heightDegrees <= 0.5) {
        return {};
    }
    const double air = 1.0 / (std::sin(heightDegrees * std::numbers::pi / 180.0) + 0.50572 * std::pow(heightDegrees + 6.07995, -1.6364)); // Kasten and Young
    const double beam = 1353.0 * std::pow(0.7, std::pow(air, 0.678));
    return {beam, 0.1 * beam};
}

} // namespace

double RoomSun::Most() const {
    return *std::max_element(watts.begin(), watts.end());
}

double RoomSun::KilowattHours() const {
    double sum = 0.0;
    for (const double each : watts) {
        sum += each / 1000.0;
    }
    return sum;
}

std::vector<RoomLight> DaylightOf(const IfcDocument& building, const Envelopes& envelopes) {
    const Light light(building);
    std::vector<RoomLight> out(envelopes.rooms.size());
    std::atomic<std::size_t> next = 0;
    const auto work = [&]() {
        for (std::size_t i = next++; i < out.size(); i = next++) {
            out[i] = LightOf(building, light, envelopes.rooms[i]);
        }
    };
    std::vector<std::future<void>> helpers;
    for (std::size_t i = 1; i < std::min<std::size_t>(std::max(1U, std::thread::hardware_concurrency()), out.size()); ++i) {
        helpers.push_back(std::async(std::launch::async, work));
    }
    work();
    for (auto& helper : helpers) {
        helper.get();
    }
    return out;
}

std::vector<RoomSun> SunIntoRooms(const IfcDocument& building, const Envelopes& envelopes, const SitePlace& place, const SunMoment& day) {
    const Light light(building);
    std::unordered_map<std::string, std::size_t> places;
    for (std::size_t i = 0; i < building.Elements().size(); ++i) {
        places[building.Elements()[i].globalId] = i;
    }
    std::array<SunAngles, 24> suns;
    for (std::size_t hour = 0; hour < suns.size(); ++hour) {
        auto moment = day;
        moment.hour = static_cast<double>(hour) + 0.5;
        suns[hour] = SunAt(place, moment);
    }
    std::vector<RoomSun> out;
    for (const auto& room : envelopes.rooms) {
        RoomSun one{room.id, room.name, {}};
        for (const auto& face : room.faces) {
            for (const auto& patch : face.patches) {
                const auto found = places.find(patch.parts.front());
                if (face.behind != Behind::Outside || found == places.end() || !IsGlass(building.Elements()[found->second])) {
                    continue;
                }
                const auto& window = building.Elements()[found->second];
                const double through = patch.area * GlassValue(building, window, kSolarGain, kSunThrough);
                const Vec3 middle = window.bounds.Center();
                for (std::size_t hour = 0; hour < suns.size(); ++hour) {
                    const auto clear = ClearDay(suns[hour].height);
                    if (clear.beam <= 0.0) {
                        continue;
                    }
                    const double height = suns[hour].height * std::numbers::pi / 180.0;
                    const double turn = SunFromY(place, suns[hour]) * std::numbers::pi / 180.0;
                    const Vec3 way{std::cos(height) * std::sin(turn), std::cos(height) * std::cos(turn), std::sin(height)};
                    const double facing = way.x * face.out.x + way.y * face.out.y + way.z * face.out.z;
                    const bool isLit = facing > 0.0 && light.SeesSun({middle.x + face.out.x * 0.01, middle.y + face.out.y * 0.01, middle.z + face.out.z * 0.01}, way, found->second);
                    // Walls see half of the sky and the ground, which gives back a fifth.
                    const double upright = face.side == EnvelopeFace::Side::Wall ? 0.5 : 1.0;
                    const double soft = clear.sky * upright + 0.2 * (1.0 - upright) * (clear.beam * std::sin(height) + clear.sky);
                    one.watts[hour] += through * ((isLit ? clear.beam * facing : 0.0) + soft);
                }
            }
        }
        out.push_back(std::move(one));
    }
    return out;
}

} // namespace spark3d::bim
