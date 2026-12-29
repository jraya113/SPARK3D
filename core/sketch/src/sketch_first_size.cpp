#include "spark3d/sketch/sketch_first_size.hpp"

#include "spark3d/sketch/sketch_editor.hpp"

#include "sketch_geometry.hpp"
#include "sketch_solve.hpp"

#include <algorithm>
#include <cmath>
#include <set>
#include <vector>

namespace spark3d::sketch {

namespace {

using document::SketchConstraintKind;
using document::SketchCurve;
using document::SketchData;

constexpr double kSame = 1.0e-6;

/// Whether a constraint names this fixed curve.
bool IsUsed(const SketchData& sketch, const SketchCurve& curve) {
    return std::any_of(sketch.constraints.begin(), sketch.constraints.end(), [&](const auto& c) {
        return std::find(c.curves.begin(), c.curves.end(), curve.id) != c.curves.end();
    });
}

/// The different places where the geometry is held. Nothing when something keeps its size, so that the rest cannot grow with it.
std::optional<std::vector<Vec2>> HeldPlaces(const SketchData& sketch) {
    std::vector<Vec2> places;
    std::set<int> held;
    std::set<int> used; // Points that the geometry or a constraint takes part in
    for (const auto& c : sketch.curves) {
        if (!c.fixed) {
            used.insert(c.points.begin(), c.points.end());
        } else if (!c.equation.Empty() || (IsUsed(sketch, c) && !SketchEditor::IsAxisLine(c))) {
            return std::nullopt; // Such as a point that lies on a projected edge
        } else if (IsUsed(sketch, c)) {
            places = {Vec2{}}; // An axis runs through the origin at every size, but not through another place.
        }
    }
    for (const auto& c : sketch.constraints) {
        used.insert(c.points.begin(), c.points.end());
        if (c.kind == SketchConstraintKind::Fixed) {
            if (c.points.empty()) {
                return std::nullopt; // A circle that keeps its size
            }
            held.insert(c.points.begin(), c.points.end());
        }
    }
    for (const auto& p : sketch.points) {
        const bool isHeld = held.contains(p.id) || (p.fixed && used.contains(p.id));
        const bool isKnown = std::any_of(places.begin(), places.end(), [&](const Vec2& at) { return Distance(at, p.at) < kSame; });
        if (isHeld && !isKnown) {
            places.push_back(p.at);
        }
    }
    return places;
}

/// Everything that is free, `factor` times as large around `center`.
SketchData Scaled(SketchData sketch, const Vec2& center, double factor) {
    const auto moved = [&](const Vec2& at) { return Vec2{center.u + factor * (at.u - center.u), center.v + factor * (at.v - center.v)}; };
    for (auto& p : sketch.points) {
        if (!p.fixed) {
            p.at = moved(p.at);
        }
    }
    for (auto& c : sketch.curves) {
        if (!c.fixed) {
            c.radius *= factor;
        }
    }
    for (auto& c : sketch.constraints) {
        c.place = {c.place.u * factor, c.place.v * factor};
    }
    for (auto& text : sketch.texts) {
        text.height *= factor;
        for (auto& outline : text.outlines) {
            for (auto& p : outline.points) {
                p = {p.u * factor, p.v * factor};
            }
            outline.radius *= factor;
        }
    }
    return sketch;
}

} // namespace

std::optional<SketchData> ScaledToFirstSize(const SketchData& sketch, int dimension) {
    const document::SketchConstraint* size = nullptr;
    for (const auto& c : sketch.constraints) {
        if (!document::IsDimension(c.kind)) {
            continue;
        }
        if (c.id != dimension) {
            return std::nullopt; // Also a driven one: the user has read a size from the sketch before.
        }
        size = &c;
    }
    if (!size || size->driven || size->kind == SketchConstraintKind::Angle || !(size->value > kSame)) {
        return std::nullopt;
    }
    const double now = MeasuredSize(sketch, *size);
    if (!(now > kSame) || std::abs(size->value / now - 1.0) < kSame) {
        return std::nullopt;
    }
    const auto places = HeldPlaces(sketch);
    if (!places || places->size() > 1) {
        return std::nullopt;
    }
    SketchData out = Scaled(sketch, places->empty() ? Vec2{} : places->front(), size->value / now);
    return SolveSketch(out).Ok() ? std::optional(std::move(out)) : std::nullopt;
}

} // namespace spark3d::sketch
