#include "rocket_solids.hpp"

#include <cmath>
#include <string>

namespace spark3d::document {

using namespace support;
using kernel::Vec2;

namespace {

constexpr double kMm = 0.001;

/// Equal pieces as bodies with numbers, such as the fins. `make` gives the one with an index from 0.
template <typename Make>
Outcome Pieces(const FeatureNode& f, const std::string& called, const std::string& id, std::size_t count, Make make) {
    FeatureOutcome outcome;
    for (std::size_t i = 0; i < count; ++i) {
        const kernel::Result<Shape> piece = make(i);
        if (!piece) {
            return Fail(piece.error);
        }
        const std::string number = std::to_string(i + 1);
        const std::string name = (f.name.empty() ? called : f.name) + " " + number;
        if (i == 0) {
            outcome.shape = piece.value;
            outcome.bodyName = name;
        } else {
            outcome.others.push_back({f.outputBodyId + id + number, name, piece.value, {}});
        }
    }
    return Outcome::Success(std::move(outcome));
}

} // namespace

Outcome MakeRocketSolids(const FeatureNode& f, const RocketPart& part, const Vec3& tip) {
    /// Moves a solid from the axis at Z = 0 to its place along the rocket.
    const auto place = [&](const kernel::Result<Shape>& solid, double start, const Vec3& aside = {}) {
        return solid ? kernel::TranslateShape(solid.value, tip + aside + Vec3{0.0, 0.0, -start / kMm}) : solid;
    };
    switch (f.type) {
    case FeatureType::RocketFins: {
        const double turn = Get(f, param::kTurnDeg, 0.0);
        return Pieces(f, "Fin", ".fin", static_cast<std::size_t>(part.fins.count), [&](std::size_t i) {
            const double angle = turn + 360.0 * static_cast<double>(i) / part.fins.count;
            return place(rocketry::MakeRocketFin(part.fins, part.bodyRadius, angle), part.start);
        });
    }
    case FeatureType::RocketMotorMount: {
        const auto tube = rocketry::MakeRocketTube(part.length, part.outerRadius, part.innerRadius);
        const auto tubeAt = [&](const Vec2& at) { return place(tube, part.start, {at.u / kMm, at.v / kMm, 0.0}); };
        auto outcome = Done(tubeAt(part.tubes.front()));
        for (std::size_t i = 1; outcome && i < part.tubes.size(); ++i) {
            const auto next = tubeAt(part.tubes[i]);
            if (!next) {
                return Fail(next.error);
            }
            const std::string number = std::to_string(i + 1);
            outcome.value.others.push_back({f.outputBodyId + ".tube" + number, "Motor tube " + number, next.value, {}});
        }
        for (std::size_t i = 0; outcome && i < part.rings.size(); ++i) {
            const RocketRing& r = part.rings[i];
            const auto ring = place(rocketry::MakeCenteringRing(r.thickness, r.outerRadius, part.outerRadius, part.tubes),
                                    r.start);
            if (!ring) {
                return Fail(ring.error);
            }
            const std::string number = std::to_string(i + 1);
            outcome.value.others.push_back({f.outputBodyId + ".ring" + number, "Centering ring " + number, ring.value, {}});
        }
        return outcome;
    }
    case FeatureType::RocketLug: {
        if (!part.buttons.empty()) {
            return Pieces(f, "Rail button", ".button", part.buttons.size(), [&](std::size_t i) {
                const auto& button = part.buttons[i];
                return place(rocketry::MakeRailButton(button, part.bodyRadius, Get(f, param::kTurnDeg, 60.0)),
                             button.position);
            });
        }
        const double turn = Get(f, param::kTurnDeg, 60.0) / kDegrees;
        const double away = (part.bodyRadius + part.outerRadius) / kMm;
        return Done(place(rocketry::MakeRocketTube(part.length, part.outerRadius, part.innerRadius), part.start,
                          {away * std::cos(turn), away * std::sin(turn), 0.0}));
    }
    default: return Done(place(rocketry::MakeRocketSection(part.section, part.front, part.rear), part.start));
    }
}

Outcome AroundRocket(const FeatureNode& f, const Outcome& made, const Vec3& tip, const rocketry::SideGroup& side) {
    if (!made) {
        return made;
    }
    const FeatureOutcome& one = made.value;
    const std::string name = !one.bodyName.empty() ? one.bodyName : f.name.empty() ? "Side booster"
                                                                                   : f.name;
    const kernel::Axis3 axis{tip, {0.0, 0.0, 1.0}};
    FeatureOutcome all;
    all.bodyName = one.bodyName;
    for (int i = 0; i < side.count; ++i) {
        const std::string number = std::to_string(i + 1);
        const std::string copy = i == 0 ? std::string() : kSideCopy + number;
        const std::string called = i == 0 ? std::string() : " (" + number + ")";
        const double angle = side.turn * kDegrees + 360.0 * i / side.count;
        const auto body = kernel::RotateShape(one.shape, axis, angle);
        if (!body) {
            return Fail(body.error);
        }
        if (i == 0) {
            all.shape = body.value;
        } else {
            all.others.push_back({f.outputBodyId + copy, name + called, body.value, {}});
        }
        for (const auto& other : one.others) {
            const auto turned = kernel::RotateShape(other.shape, axis, angle);
            if (!turned) {
                return Fail(turned.error);
            }
            all.others.push_back({other.id + copy, other.name + called, turned.value, {}});
        }
    }
    return Outcome::Success(std::move(all));
}

} // namespace spark3d::document
