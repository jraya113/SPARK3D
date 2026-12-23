#include "spark3d/generators/springs.hpp"

#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/outline_solids.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string>
#include <vector>

namespace spark3d::generators {

namespace {

using kernel::KernelAdapter;
using kernel::Result;
using kernel::Shape;
using kernel::Vec3;
using Made = Result<Shape>;

constexpr double kPi = std::numbers::pi;
constexpr double kTurn = 2.0 * kPi;
constexpr double kDegree = kPi / 180.0;
constexpr double kClose = 1.02;       // Pitch of coils that touch, in wires. They must not grow together.
constexpr double kPointsPerTurn = 24.0;
constexpr double kGroundTip = 0.25;   // How far the middle of the wire lies beyond a ground end, in wires
constexpr double kBlend = 0.25;       // Turns over which the pitch changes
constexpr double kHookBend = 1.5;     // Radius of the bend between the coils and a hook, in wires
constexpr double kHookRaise = 0.5;    // Of the middle of a hook above that bend, in coil radii
constexpr double kHookSweep = 225.0;  // Degrees

double ShearModulus(SpringMaterial m) { // MPa, EN 10270
    return m == SpringMaterial::Stainless ? 70000.0 : 81500.0;
}
double ElasticModulus(SpringMaterial m) {
    return m == SpringMaterial::Stainless ? 180000.0 : 206000.0;
}

/// Closed coils at both ends together.
double DeadCoils(const SpringSpec& s) {
    return s.kind == SpringKind::Compression && s.ends != SpringEnds::Open ? 2.0 : 0.0;
}
/// Distance of the middle of the wire from the end of the spring.
double EndOffset(const SpringSpec& s) {
    return (s.ends == SpringEnds::ClosedAndGround ? -kGroundTip : 0.5) * s.wire;
}
double CoilRadius(const SpringSpec& s) {
    return 0.5 * (s.outerDiameter - s.wire);
}
/// From the last coil of an extension spring to the inside of its hook.
double HookHeight(const SpringSpec& s) {
    return kHookBend * s.wire + (1.0 + kHookRaise) * CoilRadius(s) - 0.5 * s.wire;
}

/// Height of the middle of the wire of a compression spring after `turn` turns.
double Rise(const SpringSpec& s, double pitch, double turn) {
    if (DeadCoils(s) == 0.0) {
        return pitch * turn;
    }
    // Around the first turn the pitch grows from one that lets the coils touch to the full one. This
    // is the integral of a smooth step. The other end is the same, seen from there.
    const auto grown = [](double t) {
        const double x = std::clamp((t - 1.0) / kBlend + 0.5, 0.0, 1.0);
        return kBlend * (x * x * x - 0.5 * x * x * x * x) + std::max(0.0, t - 1.0 - 0.5 * kBlend);
    };
    const double left = s.coils + DeadCoils(s) - turn;
    const double close = kClose * s.wire;
    return close * turn + (pitch - close) * (turn < left ? grown(turn) : s.coils - grown(left));
}

/// The load that presses a disc down by `travel`. Almen and Laszlo, as in EN 16984.
double DiscLoad(const SpringSpec& s, double travel) {
    const double ratio = s.outerDiameter / s.innerDiameter;
    const double lever = std::pow((ratio - 1.0) / ratio, 2.0) /
                         ((ratio + 1.0) / (ratio - 1.0) - 2.0 / std::log(ratio)) / kPi;
    const double rise = s.discHeight - s.thickness;
    const double t = s.thickness;
    return 4.0 * ElasticModulus(s.material) / (1.0 - 0.3 * 0.3) * t * travel /
           (lever * s.outerDiameter * s.outerDiameter) * ((rise - travel) * (rise - 0.5 * travel) + t * t);
}

/// The shortest that a compression spring can be here. A little longer than in reality, because the
/// coils of one body must not touch.
double ShortestLength(const SpringSpec& s) {
    return 2.0 * EndOffset(s) + (s.coils + DeadCoils(s)) * kClose * s.wire;
}

} // namespace

Result<PressedSpring> PressInto(const SpringSpec& free, double gap) {
    using Out = Result<PressedSpring>;
    const bool isDisc = free.kind == SpringKind::Disc;
    if (!isDisc && free.kind != SpringKind::Compression) {
        return Out::Failure("Only a compression spring or a disc spring can be pressed together");
    }
    const auto facts = DescribeSpring(free);
    if (!facts) {
        return Out::Failure(facts.error);
    }
    const double least = isDisc ? free.thickness : ShortestLength(free);
    if (gap <= least + 1.0e-6) {
        const auto text = [](double mm) {
            const auto hundredths = std::lround(mm * 100.0);
            const auto rest = std::abs(hundredths % 100);
            return (mm < 0.0 ? "-" : "") + std::to_string(std::abs(hundredths / 100)) + (rest < 10 ? ".0" : ".") + std::to_string(rest);
        };
        return Out::Failure("The spring does not fit. The gap is " + text(gap) + " mm, and pressed together it needs more than " +
                            text(least) + " mm");
    }
    PressedSpring out{free};
    const double length = facts.value.length;
    out.isLoose = gap > length;
    if (!out.isLoose) {
        (isDisc ? out.spec.discHeight : out.spec.length) = gap;
        out.force = isDisc ? DiscLoad(free, length - gap) : facts.value.rate * (length - gap);
    }
    return Out::Success(out);
}

Result<SpringFacts> DescribeSpring(const SpringSpec& s) {
    using Out = Result<SpringFacts>;
    SpringFacts f;
    if (s.kind == SpringKind::Disc) {
        if (s.innerDiameter <= 0.0 || s.outerDiameter <= s.innerDiameter + 1.0e-6 || s.thickness <= 0.0) {
            return Out::Failure("The outer diameter of the disc must be larger than its hole");
        }
        const double rise = s.discHeight - s.thickness;
        if (rise <= 0.0 || rise >= 0.5 * (s.outerDiameter - s.innerDiameter)) {
            return Out::Failure("The height of the disc does not fit its thickness and diameters");
        }
        f.length = s.discHeight;
        f.solidLength = s.thickness;
        f.fullLoad = DiscLoad(s, rise);
        return Out::Success(f);
    }
    const double mean = 2.0 * CoilRadius(s);
    if (s.wire <= 0.0 || s.coils <= 0.0) {
        return Out::Failure("A spring needs a wire diameter and at least part of a coil");
    }
    if (mean < 3.0 * s.wire) {
        return Out::Failure("The coils are too narrow for this wire. The outer diameter must be at least four "
                            "times the wire diameter");
    }
    if (s.coils > 200.0) {
        return Out::Failure("A spring can have at most 200 coils");
    }
    f.totalCoils = s.coils + DeadCoils(s);
    if (s.kind == SpringKind::Torsion) {
        if (s.legLength <= 0.0) {
            return Out::Failure("The legs need a length");
        }
        f.pitch = kClose * s.wire;
        f.length = f.pitch * s.coils + s.wire;
        f.rate = ElasticModulus(s.material) * std::pow(s.wire, 4.0) / (64.0 * mean * s.coils) * kDegree;
        return Out::Success(f);
    }
    f.rate = ShearModulus(s.material) * std::pow(s.wire, 4.0) / (8.0 * std::pow(mean, 3.0) * s.coils);
    if (s.kind == SpringKind::Extension) {
        if (s.coils < 1.0) {
            return Out::Failure("An extension spring needs at least one coil");
        }
        f.pitch = kClose * s.wire;
        f.length = f.pitch * s.coils + 2.0 * HookHeight(s);
        return Out::Success(f);
    }
    if (s.coils < 1.0) {
        return Out::Failure("A compression spring needs at least one coil");
    }
    f.length = s.length;
    f.solidLength = 2.0 * EndOffset(s) + f.totalCoils * s.wire;
    f.pitch = (s.length - 2.0 * EndOffset(s) - DeadCoils(s) * kClose * s.wire) / s.coils;
    if (f.pitch < kClose * s.wire) {
        return Out::Failure("The spring is too short for its coils. Make it longer, or use fewer coils or a "
                            "thinner wire");
    }
    if (f.pitch > mean) {
        return Out::Failure("The spring is too long for its coils. Make it shorter, or use more coils");
    }
    const double index = mean / s.wire;
    const double wahl = (4.0 * index - 1.0) / (4.0 * index - 4.0) + 0.615 / index;
    f.fullLoad = f.rate * (f.length - f.solidLength);
    f.fullLoadStress = wahl * 8.0 * f.fullLoad * mean / (kPi * std::pow(s.wire, 3.0));
    return Out::Success(f);
}

Result<Shape> MakeSpring(const SpringSpec& s) {
    const auto facts = DescribeSpring(s);
    if (!facts) {
        return Made::Failure(facts.error);
    }
    if (s.kind == SpringKind::Disc) {
        const double rise = s.discHeight - s.thickness;
        const double inner = 0.5 * s.innerDiameter;
        const double outer = 0.5 * s.outerDiameter;
        return kernel::TurnPolygon(
            {{inner, rise}, {outer, 0.0}, {outer, s.thickness}, {inner, s.discHeight}});
    }

    const double radius = CoilRadius(s);
    const double turns = facts.value.totalCoils;
    const double pitch = facts.value.pitch;
    const int count = std::max(4, static_cast<int>(std::ceil(turns * kPointsPerTurn)));
    std::vector<Vec3> path;
    const auto turnAt = [&](int i) { return turns * i / count; };
    if (s.kind == SpringKind::Compression) {
        for (int i = 0; i <= count; ++i) {
            const double a = turnAt(i) * kTurn;
            path.push_back({radius * std::cos(a), radius * std::sin(a), EndOffset(s) + Rise(s, pitch, turnAt(i))});
        }
    } else {
        // Built around its middle, so that the second half is the first one turned over.
        std::vector<Vec3> upper;
        const double last = 0.5 * turns * kTurn;
        const double top = 0.5 * turns * pitch;
        const Vec3 out{std::cos(last), std::sin(last), 0.0};
        const Vec3 along{-std::sin(last), std::cos(last), 0.0};
        const auto add = [&](double outwards, double forwards, double height) {
            upper.push_back({out.x * outwards + along.x * forwards, out.y * outwards + along.y * forwards, height});
        };
        const double step = kTurn * radius / kPointsPerTurn;
        if (s.kind == SpringKind::Torsion) {
            const double slope = pitch / (kTurn * radius);
            const int points = std::max(2, static_cast<int>(std::ceil(s.legLength / step)));
            for (int i = 1; i <= points; ++i) {
                const double way = s.legLength * i / points;
                add(radius, way, top + slope * way);
            }
        } else {
            const double bend = kHookBend * s.wire;
            const double middle = top + bend + kHookRaise * radius;
            for (const double a : {30.0, 60.0, 90.0}) {
                add(radius, bend * std::sin(a * kDegree), top + bend * (1.0 - std::cos(a * kDegree)));
            }
            const int rises = std::max(1, static_cast<int>(std::ceil(kHookRaise * radius / step)));
            for (int i = 1; i < rises; ++i) {
                add(radius, bend, top + bend + kHookRaise * radius * i / rises);
            }
            const int points = static_cast<int>(kHookSweep / 15.0);
            for (int i = 0; i <= points; ++i) {
                const double a = kHookSweep * kDegree * i / points;
                add(radius * std::cos(a), bend, middle + radius * std::sin(a));
            }
        }
        for (auto p = upper.rbegin(); p != upper.rend(); ++p) {
            path.push_back({p->x, -p->y, -p->z});
        }
        for (int i = 0; i <= count; ++i) {
            const double a = (turnAt(i) - 0.5 * turns) * kTurn;
            path.push_back({radius * std::cos(a), radius * std::sin(a), pitch * a / kTurn});
        }
        path.insert(path.end(), upper.begin(), upper.end());
        double lowest = 0.0;
        for (const auto& p : path) {
            lowest = std::min(lowest, p.z);
        }
        for (auto& p : path) {
            p.z += 0.5 * s.wire - lowest;
        }
    }
    if (s.leftHanded) {
        for (auto& p : path) {
            p.y = -p.y;
        }
    }
    auto spring = kernel::MakeRoundWire(path, s.wire);
    if (spring && s.kind == SpringKind::Compression && s.ends == SpringEnds::ClosedAndGround) {
        const double side = 2.0 * s.outerDiameter;
        const auto room = KernelAdapter::MakeBox(side, side, s.length, {-0.5 * side, -0.5 * side, 0.0});
        spring = room ? KernelAdapter::Boolean(spring.value, room.value, kernel::BooleanOp::Common) : room;
    }
    return spring;
}

} // namespace spark3d::generators
