#include "lamps.hpp"

#include "sampling.hpp"

#include <algorithm>
#include <cmath>

namespace spark3d::render {

namespace {

constexpr float kSoftEdge = 0.15F; // The share of a beam in which it fades

float Squared(const Vec3f& v) { return Dot(v, v); }

} // namespace

Lamps::Lamps(const std::vector<Lamp>& lamps) {
    for (const auto& lamp : lamps) {
        const Vec3f way = lamp.target - lamp.position;
        const float distance = Length(way);
        if (!(distance > 0.0F) || !std::isfinite(distance) || !(lamp.strength > 0.0F)) {
            continue;
        }
        Ball ball;
        ball.place = lamp.position;
        ball.way = way / distance;
        // At its target a lamp is as bright as the usual surroundings are on a level surface.
        ball.power = lamp.color * (kPi * lamp.strength * distance * distance);
        ball.radius = std::clamp(lamp.radius, 1.0e-3F * distance, 0.9F * distance);
        if (lamp.beam > 0.0F) {
            const float half = 0.5F * std::clamp(lamp.beam, 1.0F, 175.0F) * kPi / 180.0F;
            ball.outer = std::cos(half);
            ball.inner = std::cos(half * (1.0F - kSoftEdge));
        }
        lamps_.push_back(ball);
    }
}

float Lamps::Beam(const Ball& ball, const Vec3f& to) {
    if (ball.outer < -1.0F) {
        return 1.0F;
    }
    const float cosine = Dot(Normalized(to - ball.place), ball.way);
    const float inside = std::clamp((cosine - ball.outer) / std::max(1.0e-6F, ball.inner - ball.outer), 0.0F, 1.0F);
    return inside * inside * (3.0F - 2.0F * inside);
}

float Lamps::SolidAngle(const Ball& ball, const Vec3f& from) {
    const float sine = std::min(1.0F, ball.radius * ball.radius / Squared(ball.place - from));
    return 2.0F * kPi * sine / (1.0F + std::sqrt(1.0F - sine));
}

Lamps::Sample Lamps::Pick(const Vec3f& from, float which, const std::array<float, 2>& u) const {
    if (lamps_.empty()) {
        return {};
    }
    const auto count = static_cast<float>(lamps_.size());
    Sample sample = Toward(std::min(lamps_.size() - 1, static_cast<std::size_t>(which * count)), from, u);
    sample.density /= count;
    return sample;
}

Lamps::Sample Lamps::Toward(std::size_t lamp, const Vec3f& from, const std::array<float, 2>& u) const {
    const Ball& ball = lamps_[lamp];
    const Vec3f to = ball.place - from;
    const float beam = Beam(ball, from);
    if (beam <= 0.0F || Squared(to) <= ball.radius * ball.radius) {
        return {};
    }
    // Every direction towards the ball is equally likely.
    const float angle = SolidAngle(ball, from);
    const float rise = u[0] * angle / (2.0F * kPi); // One minus the cosine, which stays exact for far lamps
    const float sine = std::sqrt(std::max(0.0F, rise * (2.0F - rise)));
    const float around = 2.0F * kPi * u[1];
    const Vec3f middle = Normalized(to);
    const Vec3f side = Normalized(Cross(middle, std::abs(middle.z) < 0.9F ? Vec3f{0.0F, 0.0F, 1.0F} : Vec3f{1.0F, 0.0F, 0.0F}));
    const Vec3f other = Cross(middle, side);
    Sample sample;
    sample.direction = Normalized(middle * (1.0F - rise) + side * (sine * std::cos(around)) + other * (sine * std::sin(around)));
    sample.distance = Length(to) - ball.radius;
    sample.light = ball.power * (beam / (kPi * ball.radius * ball.radius));
    sample.density = 1.0F / angle;
    return sample;
}

Vec3f Lamps::Along(const Ray& ray, float limit, const Vec3f& origin, float density) const {
    Vec3f light;
    for (const auto& ball : lamps_) {
        const Vec3f to = ball.place - ray.from;
        const float along = Dot(to, ray.direction);
        if (along <= 0.0F || along >= limit || Squared(to - ray.direction * along) > ball.radius * ball.radius ||
            Squared(ball.place - origin) <= ball.radius * ball.radius) {
            continue;
        }
        const float picked = 1.0F / (SolidAngle(ball, origin) * static_cast<float>(lamps_.size()));
        const float share = density > 0.0F ? Balance(density, picked) : 1.0F;
        light += ball.power * (Beam(ball, origin) * share / (kPi * ball.radius * ball.radius));
    }
    return light;
}

std::vector<Vec3f> Lamps::OnLevelGround(const Vec3f& point) const {
    std::vector<Vec3f> light;
    for (const auto& ball : lamps_) {
        const Vec3f to = ball.place - point;
        const float distance = Length(to);
        light.push_back(to.z > 0.0F ? ball.power * (Beam(ball, point) * to.z / (distance * distance * distance)) : Vec3f{});
    }
    return light;
}

} // namespace spark3d::render
