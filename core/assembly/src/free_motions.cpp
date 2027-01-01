#include "free_motions.hpp"

#include <cstddef>
#include <utility>
#include <vector>

namespace spark3d::assembly::solving {

/// A small motion of a part: how its middle moves, and around what it turns.
struct SmallMotion {
    Vec3 move{};
    Vec3 turn{};
};
SmallMotion operator*(const SmallMotion& m, double by) { return {m.move * by, m.turn * by}; }
SmallMotion operator+(const SmallMotion& a, const SmallMotion& b) { return {a.move + b.move, a.turn + b.turn}; }

namespace {

/// The same motions, but along the axes of the part where that is possible. `way` is the turn or the
/// move of a motion, whichever tells them apart.
std::vector<SmallMotion> AlongAxes(std::vector<SmallMotion> motions, const Plane3& place, Vec3 SmallMotion::*way) {
    std::vector<SmallMotion> square;
    const auto rest = [&](SmallMotion m, const std::vector<SmallMotion>& others) {
        for (const auto& other : others) {
            m = m + other * -Dot(m.*way, other.*way);
        }
        return m;
    };
    for (const auto& each : motions) {
        const auto m = rest(each, square);
        if (const double length = Length(m.*way); length > 1.0e-6) {
            square.push_back(m * (1.0 / length));
        }
    }
    std::vector<SmallMotion> out;
    while (out.size() < square.size()) {
        SmallMotion best;
        double longest = 0.0;
        for (const Vec3& axis : {place.xDir, Cross(place.normal, place.xDir), place.normal}) {
            SmallMotion onAxis;
            for (const auto& each : square) {
                onAxis = onAxis + each * Dot(axis, each.*way);
            }
            onAxis = rest(onAxis, out);
            if (const double length = Length(onAxis.*way); length > longest + 1.0e-6) {
                longest = length;
                best = onAxis * (1.0 / length);
            }
        }
        if (longest == 0.0) {
            break;
        }
        out.push_back(best);
    }
    return out;
}

} // namespace

FreeMotions SplitMotions(const Matrix& can, const RigidPart& part, double size) {
    const auto combine = [&](const Matrix& factors) {
        std::vector<SmallMotion> out(factors.Columns());
        for (std::size_t f = 0; f < factors.Columns(); ++f) {
            for (std::size_t c = 0; c < can.Columns(); ++c) {
                out[f] = out[f] + SmallMotion{{can(0, c), can(1, c), can(2, c)}, {can(3, c), can(4, c), can(5, c)}} * factors(c, f);
            }
        }
        return out;
    };
    Matrix turns(3, can.Columns());
    for (std::size_t c = 0; c < can.Columns(); ++c) {
        for (std::size_t k = 0; k < 3; ++k) {
            turns(k, c) = can(3 + k, c);
        }
    }
    const Matrix still = NullSpace(turns, 1.0e-6); // These do not turn it.
    FreeMotions out;
    for (const auto& each : AlongAxes(combine(still), part.place, &SmallMotion::move)) {
        out.slides.push_back(each.move);
    }
    for (const auto& each : AlongAxes(combine(NullSpace(Transposed(still), 1.0e-6)), part.place, &SmallMotion::turn)) {
        out.turns.push_back({each.turn, CenterOf(part) + Cross(each.turn, each.move) * size});
    }
    return out;
}

} // namespace spark3d::assembly::solving
