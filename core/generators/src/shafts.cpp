#include "spark3d/generators/shafts.hpp"

#include "spark3d/generators/keyways.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/outline_solids.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <algorithm>
#include <cmath>
#include <string>

namespace spark3d::generators {

namespace {

using kernel::KernelAdapter;
using kernel::Result;
using kernel::Shape;
using kernel::Vec2;
using Made = Result<Shape>;

constexpr double kSame = 1.0e-6;

double EndOf(const ShaftSection& s) {
    return s.endDiameter > 0.0 ? s.endDiameter : s.diameter;
}
bool IsRound(const ShaftSection& s) {
    return std::abs(EndOf(s) - s.diameter) < kSame;
}
std::string Piece(std::size_t index) {
    return "Section " + std::to_string(index + 1);
}

/// What is wrong with the numbers, or nothing.
std::string Problem(const ShaftSpec& spec) {
    if (spec.sections.empty()) {
        return "A shaft needs at least one section";
    }
    if (spec.endChamfer < 0.0 || spec.shoulderFillet < 0.0 || spec.bore < 0.0) {
        return "The chamfer, the fillet and the bore cannot be negative";
    }
    for (std::size_t i = 0; i < spec.sections.size(); ++i) {
        const auto& s = spec.sections[i];
        if (s.diameter <= 0.0 || s.endDiameter < 0.0 || s.length <= 0.0) {
            return Piece(i) + " needs a diameter and a length";
        }
        if (spec.bore >= std::min(s.diameter, EndOf(s)) - kSame) {
            return "The bore is wider than section " + std::to_string(i + 1);
        }
        if (s.keyLength <= 0.0) {
            continue;
        }
        const auto key = KeyForShaft(s.diameter);
        if (!IsRound(s)) {
            return Piece(i) + " is a cone, so it cannot have a keyway";
        }
        if (!key) {
            return Piece(i) + " cannot have a keyway: there is a standard one only from 6 to 130 mm";
        }
        if (s.keyLength <= key->width) {
            return "The keyway of section " + std::to_string(i + 1) + " must be longer than its width of " +
                   std::to_string(static_cast<int>(key->width)) + " mm";
        }
        if (s.keyLength > s.length) {
            return "The keyway of section " + std::to_string(i + 1) + " is longer than the section";
        }
        if (0.5 * (s.diameter - spec.bore) <= key->shaftDepth) {
            return "The keyway of section " + std::to_string(i + 1) + " would cut into the bore";
        }
    }
    const double smallestEnd = std::min(spec.sections.front().diameter, EndOf(spec.sections.back()));
    if (2.0 * spec.endChamfer >= smallestEnd - spec.bore || spec.endChamfer >= spec.sections.front().length ||
        spec.endChamfer >= spec.sections.back().length ||
        (spec.sections.size() == 1 && 2.0 * spec.endChamfer >= spec.sections.front().length)) {
        return "The chamfer is too large for the ends of the shaft";
    }
    return {};
}

/// A key of this height that lies in its groove.
Made KeyInPlace(const ShaftSection& s, double from, double height) {
    KeySize size = *KeyForShaft(s.diameter);
    const double bottom = 0.5 * s.diameter - size.shaftDepth;
    size.height = height;
    const auto key = MakeKey(size, s.keyLength);
    return key ? kernel::PlaceOnFrame(key.value, {{bottom, 0.0, from + 0.5 * s.length}, {1, 0, 0}, {0, 0, 1}}) : key;
}

} // namespace

Result<Shape> MakeShaft(const ShaftSpec& spec) {
    if (auto problem = Problem(spec); !problem.empty()) {
        return Made::Failure(std::move(problem));
    }
    using Kind = kernel::SketchCurveKind;
    std::vector<kernel::ProfileCurve> outline;
    Vec2 at{0.0, 0.0};
    const auto lineTo = [&](const Vec2& to) {
        if (std::hypot(to.u - at.u, to.v - at.v) > kSame) {
            outline.push_back({Kind::Line, {at, to}, 0.0});
        }
        at = to;
    };
    const double c = spec.endChamfer;
    const double fillet = spec.shoulderFillet;
    double height = 0.0;
    lineTo({0.5 * spec.sections.front().diameter - c, 0.0});
    lineTo({0.5 * spec.sections.front().diameter, c});
    for (std::size_t i = 0; i < spec.sections.size(); ++i) {
        const auto& s = spec.sections[i];
        height += s.length;
        const double radius = 0.5 * EndOf(s);
        if (i + 1 == spec.sections.size()) {
            const double lean = c / s.length * (radius - 0.5 * s.diameter);
            lineTo({radius - lean, height - c});
            lineTo({radius - c, height});
            break;
        }
        const auto& next = spec.sections[i + 1];
        const double step = 0.5 * next.diameter - radius;
        // Only a corner between a cylinder and a flat shoulder is rounded.
        const bool rounded = fillet > 0.0 && std::abs(step) > kSame && IsRound(step > 0.0 ? s : next);
        if (rounded) {
            const double room = step > 0.0 ? height - at.v : next.length - (i + 2 == spec.sections.size() ? c : 0.0);
            if (fillet >= std::abs(step) - kSame || fillet >= room - kSame) {
                return Made::Failure("The fillet does not fit the shoulder between sections " +
                                     std::to_string(i + 1) + " and " + std::to_string(i + 2));
            }
        }
        if (rounded && step > 0.0) {
            lineTo({radius, height - fillet});
            const Vec2 center{radius + fillet, height - fillet};
            const Vec2 end{radius + fillet, height};
            outline.push_back({Kind::Arc, {center, end, at}, 0.0});
            at = end;
        } else {
            lineTo({radius, height});
        }
        if (rounded && step < 0.0) {
            const double inner = 0.5 * next.diameter;
            lineTo({inner + fillet, height});
            const Vec2 end{inner, height + fillet};
            outline.push_back({Kind::Arc, {{inner + fillet, height + fillet}, end, at}, 0.0});
            at = end;
        } else {
            lineTo({0.5 * next.diameter, height});
        }
    }
    lineTo({0.0, height});
    lineTo({0.0, 0.0});
    auto shaft = kernel::TurnOutline(outline);
    if (shaft && spec.bore > 0.0) {
        const auto drill = KernelAdapter::MakeCylinder(0.5 * spec.bore, height + 2.0, {{0.0, 0.0, -1.0}, {0, 0, 1}});
        shaft = drill ? KernelAdapter::Boolean(shaft.value, drill.value, kernel::BooleanOp::Cut) : drill;
    }
    double from = 0.0;
    for (const auto& s : spec.sections) {
        if (shaft && s.keyLength > 0.0) {
            const auto groove = KeyInPlace(s, from, 0.5 * s.diameter);
            shaft = groove ? KernelAdapter::Boolean(shaft.value, groove.value, kernel::BooleanOp::Cut) : groove;
        }
        from += s.length;
    }
    return shaft;
}

Result<std::vector<Shape>> MakeShaftKeys(const ShaftSpec& spec) {
    using Out = Result<std::vector<Shape>>;
    if (auto problem = Problem(spec); !problem.empty()) {
        return Out::Failure(std::move(problem));
    }
    std::vector<Shape> keys;
    double from = 0.0;
    for (const auto& s : spec.sections) {
        if (s.keyLength > 0.0) {
            const auto key = KeyInPlace(s, from, KeyForShaft(s.diameter)->height);
            if (!key) {
                return Out::Failure(key.error);
            }
            keys.push_back(key.value);
        }
        from += s.length;
    }
    return Out::Success(std::move(keys));
}

} // namespace spark3d::generators
